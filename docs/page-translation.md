# Page translation (#124)

Modern Summit offers local page translation when a page's detected language
differs from the language translations go to (Preferences › Languages, by
default the first language in the system Locale preferences). The native
notice offers **Translate** and **Not Now**, a translate button in the address
field has the languages and rules, View → Translate Page reopens the offer, and
**Show Original** restores the original text. Selected and typed text are
translated too (#334, below).

The first translation downloads verified language files, usually 20–60 MB per
direction. Later translations reuse the cache in the profile's
`TranslationModels` directory. Page text stays on the device. The translator
runs in a private hidden WebKit view with a self-only content security policy;
the native downloader fetches only the selected model files. Downloads can be
cancelled, and partial or unverifiable files are never used.

The pinned registry has Mozilla's Firefox Translations models: 57 languages
to and from English (#334, below). Pairs without
a direct model use English as an intermediate language when both directions
are available. An unsupported Locale language is never silently replaced with
English; the manual command explains that the pair is unavailable.

Translation covers eligible text in the main document body, including new
content and text the website later changes. It preserves elements, links,
listeners and form values. It skips editable content, code, hidden subtrees,
`translate="no"`, and `.notranslate`. Since #334 it also covers same-origin
frames, open shadow trees, the document title and the `title`, `alt`,
`placeholder` and `aria-label` attributes. Work and retained originals have
limits; the notice identifies a partial translation when a limit is reached.

**Reader view** shows an article in one language. Opened while a page is
translated only in part, it takes the page's own text; opened on a translated
page, it takes the translation. `settle()` in `document.js` decides by the text
that is left, not by the notice, and gives the page its own text back first
(Linux and air/OS; Windows does so by the state of its notice). Back on the page, the
translation is offered again.

## Automatic translation with Blend in (#521)

This is **off by default**. Enable Blend in and automatic translation in
Preferences › Languages on air/OS, Preferences › General › Translation on
Linux, or Settings › Fingerprinting on Android. The target is the translation
language chosen in Summit or the app's own system locale. A page can still
see US English through the language APIs and requests. Its scripts can read
the translated text in the document and may infer the reader's language.
Translation can make mistakes. The content, prices and regional edition
remain those the site served, even when it now reads in another language.

The extra rule runs for the selected page when Blend in sets the session's
language. A site or language exclusion wins. An explicit Always Translate
language rule on desktop keeps its existing behaviour. Automatic translation
with Blend in uses only downloaded models, including both directions of a
route through English. A missing file leaves the original page and the
usual translation offer, if enabled. Workers check file sizes and SHA-256
before using them. A verification failure cannot trigger a silent download.
Choose Show Original to undo a translation or Never Translate for the site
to keep the original on future visits. Manual translation remains available.

On Android the page menu has **Translate Page…**, **Show Original** and
the site rule. Review shows the size before downloading from Mozilla.
Files in app-private storage are shared with private tabs and persist
until app data is cleared. Remove exclusions in Settings › Fingerprinting.
Tor tabs skip translation. With a custom proxy, Android can use installed
language files but does not download them. Switching tabs, leaving the app
or memory pressure stops ongoing work. A completed translation releases
its idle worker after about 15 seconds and can restart it for new text.

To check the behaviour, select French as the target, enable both switches
and load `page-translation.html` from the test server. Accept the German to
English and English to French models, then reload. Check the French heading,
US English in `navigator.languages` and the request headers, dynamic text,
and Show Original. Reload after excluding the site and again after removing
the exception. With either direction unavailable, verify the page stays in
German until the user asks to download it.

Implementation and acceptance for
[issue #124](https://github.com/jmgasper/summit/issues/124) are described below.

## Language detection

`src/core/PageLanguage.cpp` uses the pinned CLD2 library in `vendor/cld2` to
detect the dominant language of a bounded plain-text sample. Detection runs
locally. It validates UTF-8, rejects samples over 64 KiB, and requires CLD2's
confidence flag, at least 200 text bytes and an 80% majority before suggesting
translation. A short title or a page split evenly between languages therefore
does not trigger an automatic offer. The page's `lang` attribute does not
override the statistical result.

The target is the first language selected in the system's Locale preferences.
`PreferredPageLanguage` normalizes Haiku locales such as `en_AU` to language
keys without silently choosing a secondary or more widely supported language.
Regional English, French and similar variants compare as the same language;
the simplified and traditional Chinese writing systems remain distinct.

`tests/PageLanguageTests.cpp` passes **90 checks** on Linux and the native
airOS x86_64 workstation (22 October 2026). These cover English, German, French,
Spanish, Russian, Japanese, simplified and traditional Chinese, mixed and
short text, malformed UTF-8, the sample limit and locale normalization. All
14 host CTest targets also pass. CMake and Make share
`vendor/cld2/sources.list`; the standalone modern-browser builder has the same
sources in its literal list, which release CI parses. A small documented
upstream patch preserves one generated table's unsigned initialization under
modern C++. Its license is included in the browser packaging paths and in
`docs/cld2-license.txt` for CI's documentation-based package layout.
The patched C++23 table's native `.rodata` bytes match the original C++98
object exactly; the native detector checks pass under both standards.

## Local translation prototype

The native workstation successfully ran
[`@browsermt/bergamot-translator` 0.4.9](https://www.npmjs.com/package/@browsermt/bergamot-translator/v/0.4.9)
with its German-to-English model. This is an engine feasibility check, not
page-translation acceptance. The npm archive's SHA-512 integrity and all
three model files' SHA-256 hashes were verified before the test.

The input was:

> Guten Morgen! Dies ist ein Test der lokalen Übersetzung. Der Browser
> übersetzt diese Seite auf Ihrem Computer. Die Texte verlassen das Gerät nicht.

The output was:

> Good morning! This is a test of local translation. The browser translates
> this page on your computer. The texts do not leave the device.

The first run used a localhost fixture in Summit on engine `eb9af69`, with
one worker and the portable WebAssembly matrix routines (`useNativeIntGemm:
false`), and completed in **1,205 ms** including initialization and loading
the already-downloaded model. A separate native probe then completed the
same translation in **1,224 ms** in a hidden `BWebKitView`, with a private
context and browser-owned `summit-translate:` resource handler. Its CSP
allowed only its own scripts, worker and model requests. That probe exited
normally after destroying the view and draining native UI teardown.

The prototype reads local files; no page text is sent to a translation
service. The three model files occupy 22,972,674 bytes. The integration below
connects the model downloader and cache to the browser UI.

The package passes its options object to the worker through structured clone;
passing an `onerror` function in that object fails with `DataCloneError`.
The successful probes pass only serializable options. Integration must handle
worker failure without leaving requests pending.

## Native integration acceptance

On the airOS workstation, the browser detects the German acceptance fixture
and offers English from the system Locale preferences. Its first download
verifies all 22,972,674 bytes before starting the worker. The private WebKit
context is created asynchronously on the application thread, as the embedding
API requires; resource handling and UI updates run on their own loopers.

The initial integration passes **20 native checks** using
`tests/fixtures/page-translation.html`. They verify real German-to-English
output, spacing around an inline link, retained element identities, preserved
event listeners, form values and excluded text, new content translated without
another click, and original text restored after the website moves a node.
Restoration also preserves a later website edit. The fixture's strict CSP and
a conflicting website-global controller do not interfere with translation.
The owned browser exits cleanly with its translation view and worker running.

Another **10 native checks** cover cancellation of a real cold download,
removal of partial files, an actionable error when the download host is
unavailable, cached translation with downloads blocked, delayed article
content, fresh state after reload, rejection of late results during navigation,
and clean shutdown. A separate cache-recovery check corrupts one byte of the
5,047,568-byte lexicon without changing its size: Summit rejects it, downloads
a verified replacement, and successfully translates the page. The visible
native offer and completion notices were also inspected on screen.

Moving a translated tab to another window preserves its text and resumes
translation of new content there. Show Original in the receiving window
restores the same document's original text. The move test also found a
pre-existing close-handshake bug: setting the source window's closing flag
before requesting close left it hidden and prevented application shutdown.
Detaching the final tab now enters the normal close handshake directly.
Four native checks confirm the empty source window closes, translation resumes
in the destination, the original text restores, and the browser exits normally.

To repeat the main flow, serve `tests/fixtures` over HTTP, open
`page-translation.html` with English first in Locale preferences, and choose
Translate in the notice. `translationFixture.snapshot()` reports the current
and original texts, element identity and form values. Use
`translationFixture.add()` to insert new German text, and
`translationFixture.moveAndEdit()` before Show Original to check restoration
after moving a node and preserving a website edit. The `?delayed` variant adds
the article after the load event. Use a separate test profile for cancellation
or cache corruption checks.

`tests/TranslationModelsTests.cpp` passes **388 checks** (69 before #334) for direct and intermediate routes,
unsupported languages, all pinned model configurations, and malformed model
URLs, sizes and hashes. The worker is the unmodified pinned upstream package;
see `resources/translation/sources.json`, `docs/bergamot-license.txt` and
`docs/translation-runtime-notices.txt` for integrity, source and licenses.

## Retaining original DOM nodes

The modern API now has a five-argument `EvaluateJavaScriptIsolated` overload.
Setting its final `keepWorld` argument to `true` reuses one browser-owned
content world for the view. Translation can retain references to text nodes
and their originals without adding properties or identifiers to the website's
world. A new document has new globals; another view has an independent world.
The view releases the retained world on the WebKit main thread when closing.
The existing four-argument API still creates a fresh world on every call.

Both forms check the load generation before execution and before accepting
the result, and neither grants nor consumes user activation. The native
`tests/NativeIsolatedWorldTests.cpp` acceptance program passes **18 checks**
on the workstation, including restoring the same node after the website moves
it, page-global and prototype isolation, independent views, fresh calls,
navigation, stale requests that must not run, and normal teardown. The test
uses its own private context and local scheme handler; it needs no network
or existing browser profile.

## Translate button, rules, text and more languages (#334)

From the Brave and Vivaldi review (#317), against Vivaldi Translate. Vivaldi
sends text to its own servers; Summit still translates on the computer.

**The address field's translate button** (both looks, not in the mobile
view) shows on pages in another language, coloured while the page is
translated. Its menu: Translate to *language* / Show Original, Translate
From › and Translate To › (every language; a pair without a direct model
goes through English), **Always Translate *language***, **Never Translate
*language***, **Never Translate *site***, **Offer to Translate Pages**,
Translate Text… and Language Settings…. A site's rule comes first, then the
language's, then the offer switch (`DecideTranslation` in
`src/core/Profile.cpp`): never means no notice (the button stays), always
translates as the page loads. The rules are in `profile.json` under
`translation` (`offer`, `autoBlendIn`, `target`, `always`, `never`, `neverSites`,
`keepHistory`, `history`).

**Preferences › Languages** (`src/ui/LanguagePreferences.cpp`): the language
pages and text go to (the system's, or any other), the offer switch, the
rules (Add Rule › Always / Never Translate, Remove), and the **language
packs**: each language with the size of its models both ways, downloaded or
not. Download fetches and verifies a pack ahead of time
(`PageTranslator::Download`), Remove deletes its files (those no other pack
uses) and says how much was freed.

**Translate Selection** in the page's context menu opens a small window at
the selection: the source language detected (CLD2) or chosen, the target,
swap, the translation and Copy. **View › Translate Text…** (and the button's
menu) opens the **Translate** window for typed or pasted text: it translates
0.7 s after typing stops, keeps a **history** (the last 50, text typed on in
the same window within a minute replaces its own entry; Open, Copy, Delete,
Clear All; turning "Keep a history" off clears it). Private windows get their
own Translate window, which keeps no history. Both windows run their own
translator (`PageTranslator` with `TranslateText`, `service.js`
`translateText`, paragraph by paragraph, up to 20,000 characters).

**Released when idle**: a window's page translator drops its hidden view,
worker and models after five minutes without new text, the Translate
windows' after two minutes; the next translation loads them again. A
translated page keeps watching for new text and reloads the models only when
there is some.

**More languages**: `resources/translation/models.json` is now written by
`tools/update-translation-models.py` from Mozilla's Firefox Translations
collection (Remote Settings `translations-models`): for each direction the
newest released version Firefox's desktop release channel gets, every file
with its attachment URL, size and SHA-256. On 3 December 2026: **114
directions, 57 languages and English**, 3.74 GB in all, every model
`int8shiftAlphaAll`. Among them Arabic, Japanese, Korean, Chinese
(Simplified and Traditional), Hindi, Bengali, Persian, Hebrew, Turkish,
Ukrainian and Vietnamese; a direction is 20–60 MB (English to Japanese
splits its vocabulary into source and target files, which `service.js`
already supports). The pinned bergamot-translator 0.4.9 worker runs these 2.x
models unchanged. Summit reads only the pinned file: downloads go only to
`firefox-settings-attachments.cdn.mozilla.net/main-workspace/translations-models/`,
with plain file names, and are verified as before. CLD2's Norwegian ("no")
maps to Bokmål ("nb"); `zh-TW`/`zh-HK` give Traditional Chinese.

Checked on the X399 (air/OS, 3 December 2026), bundle e6 + a6:

- A German page with a same-origin frame, an open shadow tree, a title and
  `alt`/`title`/`placeholder`/`aria-label` attributes: all of them came back
  in English ("Welcome to our site", "A dog plays in the garden", "Search
  here for articles", "Close page"), `lang` became `en`; Show Original put
  every one back and removed `lang` again.
- Always Translate German: saved, and the page translated itself on reload.
  Never Translate the site: the page went back to German, and after a reload
  there was no notice and no translation, with the button still there.
- Translate Selection: the small window at the point, "Good morning! How are
  you today? I hope you slept well.", German detected. The Translate window:
  Japanese detected and translated to English, swap gave English to
  Japanese; all three in the history.
- Preferences › Languages: the rules listed, 57 packs with sizes; Danish
  (44 MB) downloaded and then removed ("44 MB freed").
- Idle release: five minutes after the last translation, the translators'
  web and network processes were gone.

**Speed and memory** (bergamot 0.4.9, one worker, portable matrix code, a
sentence of about 100 characters then the same 20 times):

| Machine | Direction | Model load | First sentence | Speed |
|---|---|---|---|---|
| X399 (Threadripper, x86_64) | German → English 2.0 | 142 ms | | 1,145 chars/s |
| X399 | English → Japanese 2.3 | | | 984 chars/s |
| X399 | Japanese → English 2.1 | | | 657 chars/s |
| Raspberry Pi 4 (Cortex-A72 1.5 GHz) | German → English | 846 ms | 4.8 s | 453 chars/s |
| Raspberry Pi 4 | English → Japanese | 678 ms | 3.6 s | 406 chars/s |

On the Pi 4 the web process running the translator held about 427 MB with
one direction loaded (most of it the worker's WebAssembly memory), which is
why the translators are released when idle. The ROCK 5 (and the Cubie and
Dragon boards) were off or unreachable when this was measured; the Pi 4 is
the slowest arm64 board air/OS supports.

Not done: the selection window does not replace text in editable fields.

## On Windows (#745)

`windows/Translation.cpp` follows the Linux front end: the same page script, detector, offer rules, model registry and
translator page. The button at the end of the address field, **Page → Translate page** and the command Translate Page
start it; the bar over the page has the offer, the progress and Show original; **Preferences → Languages** has the
target, the offer switch and the rules, to take them back.

The engine's Windows port has no URL schemes of an application's own, so the translator's page and the models come
from a small HTTP server on 127.0.0.1 (`windows/LoopbackServer.cpp`): a port Windows chooses, only while the
translator is there, only for the `Host` it is reached by, and only below a path with 256 random bits. The page has
the content policy above, a session in memory and no proxy. Translation rules cannot be changed in private windows,
and Tor windows have no translation. The page script runs in a world of Summit's own when the engine offers
`WKSummitEvaluateJavaScriptInWorld`, and in the page's world until then: a page can then see that it is translated.

**Translate Selection** in the menu of selected text, and **Translate text…** in the Page menu and the translate button's
menu, open the Translate window (`windows/TranslateText.cpp`): as on Linux, with the page translator, up to 20,000
characters and no history. A page translation in progress stops for it and goes on afterwards.

Reader view shows an article in one language: a page that is translated only in part gets its own text back first, a page
that is translated is read in the translation. A long article takes minutes on a slow computer (42,000 characters took
94 s in a busy virtual machine); the bar stays until the end, and what is on screen comes first.

There is no Blend in on Windows, so no option to translate automatically with it either: the engine there has no
fingerprinting protection.

## What is on screen first (#618)

Pages used to be read in document order, 24,000 bytes per call, and nothing
changed until the whole call was translated. Now:

- **Order.** `collect()` surveys the page once and sorts the text into three
  bands: in the viewport, the next two screens below it (and the title), then
  the rest. A scroll marks the survey stale, so the next batch starts from the
  new viewport. Text the site adds or edits is surveyed again as before.
- **Batches.** At most 8 groups and 4,000 bytes per call (about 3.5 s on the
  X399), and a batch that holds text in view ends with it. The first batch of
  a page is small (800 bytes, 2 groups) so that something changes quickly.
- **Results as they arrive.** Each batch is applied as soon as it comes back.
  While the translator works on one batch, the front end collects the next one
  (air/OS `BrowserWindowTranslation.cpp`, Linux `Translation.cpp`, Android
  `PageTranslation.kt`, Windows `Translation.cpp`). Cancel, Show
  Original and navigation fail every id still pending, the batch read ahead
  included, so the page collects them again next time.
- **Fallback.** When the translator drops or reorders the markers of a group
  (it did on the full markup of a long Wikipedia article, which then failed
  with "could not process this page"), `service.js` translates that group's
  spans as plain text one by one instead of failing the page.

The limits on retained text are unchanged. `tests/translation/order.js`
(CTest `summit_translation_order`) checks the order at the top and in the
middle of a long page, batch sizes, a scroll while translating, a site edit
during translation, Show Original, cancelling part-way, excluded text and the
retained-text limit.

**Measured** in a QEMU VM on air/OS (VM numbers; the translator ran at about
330 chars/s there), German Wikipedia "Geschichte Berlins" with links and
references unwrapped (about 205 KB of text), Always Translate German, window
1121×681, time from the load event until text in view changed. Builds
alternated A B B A:

| Position | Before: first = all in view | After: first in view | After: all in view |
|---|---|---|---|
| Top | 72.9 s (70.2-78.1, 3 runs) | 4.2 s (3.6-4.5) | 8.7 s (8.0-9.4) |
| Middle (scrolled at load) | 336.7 s, 359.9 s | 7.8 s, 7.8 s | 21.4 s, 21.1 s |

The same article with its full markup failed before; after, first text in
view came at 5.8 s and all of it at 35.4 s. Scrolling to the middle 7 s into
a translation from the top: the new viewport was translated 21.5 s later
(the batch in flight and the one read ahead go first). No arm64 figure was
taken for this change.
