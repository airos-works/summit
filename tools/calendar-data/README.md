# Month starts for the Chinese and Dangi calendars

The engine uses one small table per calendar for lunar years 1900 through
2100. The tables come from the public ICU4X date API. Each entry records
the Julian day of New Year, the 29 or 30 days in each month, and which
month repeats. The engine uses ICU4C outside this interval. ICU4C versions
before 78 use different year fields and retain their native calendars.

To refresh the tables, use a Rust toolchain compatible with the pinned
crate. Run the following from the Summit root with WEBKIT set to the
patched WebKit checkout. Normal Summit builds need no Rust installation.

```sh
(
    set -eu
    data=$(mktemp)
    trap 'rm -f "$data"' EXIT
    cargo run --locked --manifest-path tools/calendar-data/Cargo.toml --quiet > "$data"
    cp "$data" "${WEBKIT:?}/Source/JavaScriptCore/runtime/IntlLunisolarData.h"
)
```

Review any changed dates against the [Hong Kong Observatory tables](https://www.hko.gov.hk/en/gts/time/conversion.htm)
and the corresponding Korean calendar before regenerating the engine patch.
The [Unicode license](LICENSE) applies to ICU4X and the generated data.
