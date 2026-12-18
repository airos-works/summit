# Bundled emoji and web fonts

Summit carries Noto Color Emoji in the scalable COLRv1 format and Noto Emoji
for monochrome text presentation. Pages can render emoji without installing a
font package. Faces, skin tones, flags, keycaps and joined sequences use the
same fonts in DOM text and Canvas. The text variation selector (U+FE0E) can
select the monochrome font; U+FE0F requests emoji presentation.

Summit on air/OS and Haiku also includes [Liberation Fonts](https://github.com/liberationfonts/liberation-fonts)
2.1.5 in regular, bold, italic and bold italic. These preserve common web font
metrics when the requested font is missing (#532).

| Requested family | Bundled face |
| --- | --- |
| Arial, Helvetica, Helvetica Neue | Liberation Sans |
| Times, Times New Roman | Liberation Serif |
| Courier, Courier New | Liberation Mono |

With fingerprinting protection on, the aliases and the three Liberation
family names use Summit's own files, even if a different version is installed.
With protection off, a matching installed face can be used first. Generic CSS
families such as `sans-serif` retain their existing system and Noto choices.
The [Liberation licence](../resources/fonts/Liberation-OFL.txt) accompanies
the fonts in the profile. All 12 files and their source package are pinned
in the same manifest as the emoji fonts.

The unmodified fonts and their licenses are embedded in `Summit.rdef`, so both
native packages and standalone builds carry them. The air/OS package is the
exception: it installs them in `data/Summit/Fonts`, where its web processes
(which run as their own account, #522) can read them, and its executable does
not carry them again (11 MB less). Elsewhere, before initializing WebKit,
Summit checks the executable stamp and the file sizes in the profile's
`Fonts` directory. A changed executable or a missing or resized file triggers
a full comparison and atomic replacement of mismatched files. It writes a local
fontconfig configuration that includes the system or inherited configuration
and adds this font directory. WebKit's helper processes inherit it. System font
files and settings are unchanged, and existing user fontconfig aliases remain
available. Browser-launched web apps retain the original configuration through
`SUMMIT_BASE_FONTCONFIG_FILE` rather than including another profile's generated
file.

Using scalable color outlines also avoids relying on the system's bitmap emoji
font discovery. The X399 workstation had `NotoColorEmoji.ttf` installed, but
fontconfig did not list it or select it for its family name. The bundled COLRv1
font is discovered by the private configuration.

Sources and checksums are pinned in
[`resources/fonts/sources.json`](../resources/fonts/sources.json). Both fonts
use the SIL Open Font License 1.1; their complete licenses also accompany the
package documentation in [emoji-font-licenses.txt](emoji-font-licenses.txt).
Upstream projects: [Noto Emoji](https://github.com/googlefonts/noto-emoji) and
[Google Fonts' monochrome Noto Emoji](https://github.com/google/fonts/tree/main/ofl/notoemoji).
The configuration follows [fontconfig's documented directory, include and alias elements](https://fontconfig.pages.freedesktop.org/fontconfig/fontconfig-user.html).

## Choosing the color font (#131)

For a character the page's fonts lack, the engine takes the first font in
fontconfig's sorted list that covers it. On air/OS hrev60207+2009 (X399, 29
October) that was the profile's monochrome `NotoEmoji.ttf`, ahead of
`Noto-COLRv1.ttf`, so emoji in ordinary text came out as gray outlines (GitHub's
docker organisation page, #131). A page naming `emoji` or `Noto Color Emoji`
was not affected. The checks passed on 21 October; the system's fontconfig
defaults, broken until 27 October, may have changed the order since.
`SkiaSystemFallbackFontCache` now records each font's `FC_COLOR` and, for a
cluster meant as emoji (an emoji-presentation character, U+FE0F or the emoji
locale `und-Zsye`), takes the first color font that covers it; a monochrome one
only when no color font does. U+FE0E keeps text presentation.
`SUMMIT_FALLBACK_TRACE=1` logs each fallback choice (`Summit fonts: fallback for
U+1F64C (3 code units, und-Zsye, color) -> .../Fonts/Noto-COLRv1.ttf`).

## Verification

`tools/test-emoji.py` runs the real browser with an isolated profile. Its
`tests/fixtures/emoji.html` measures rendered Canvas pixels and glyph advances,
so a missing glyph box, monochrome fallback for a colored emoji, or a broken
joined sequence cannot pass by merely claiming that a font loaded. Noto's
current family symbol is intentionally grayscale and is checked accordingly.

```sh
python3 tools/test-emoji.py \
  --browser /path/to/Summit --control /path/to/summitctl
```

The control helper is built from `tools/bench/summitctl.cpp`. Use `--shell`,
`--host` and `--directory` for a workstation rather than the default Haiku VM,
with the engine bundle's usual graphics and library environment.

The test checks 12 samples on initial launch, in a private window, after
repairing a deliberately corrupted cached font, and with an inherited
fontconfig configuration. It checks the web aliases in layout, canvas and
`local()`, including all four styles. It verifies the embedded file hashes,
XML escaping in profile paths, preservation of custom font aliases, normal
browser shutdown and no fresh native debugger events. It also saves a native
PNG screenshot in the test profile.

On 2026-10-21, these checks passed on stock Haiku R1/beta6 at 100% display scale
and on the air/OS workstation at 200%. Each run checked 48 rendered samples
across the four launch modes, for 96 total. The native 200% screenshot also
confirmed color emoji and joined sequences in ordinary DOM text. Both runs
finished without fresh native debugger events.
