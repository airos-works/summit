#!/usr/bin/env python3
"""Watch the libraries Summit bundles for security releases (#460).

Reads the pinned versions from airos-ci (forks/forks.json + forks.lock.json:
the forks Summit's engine and Tor component are built from; deps/recipes: the
image's OpenSSL, curl and HTTP/3 libraries, at whose versions Summit builds its
own curl and QUIC libraries; summit/build-deps.sh: Summit's own OpenSSL 4), from this
repository (engine/*.lock.json; the Android build's own cerbero recipes) and,
when given, from a wpe-android-cerbero checkout (the Android APK's GLib,
libsoup, GStreamer, OpenSSL...). For each library it asks OSV.dev which known
vulnerabilities affect the pinned upstream tag (the "GIT" ecosystem, which
OSV fills from CVE records with git ranges and from OSS-Fuzz) and finds the
newest upstream release with `git ls-remote --tags`. Debian's source package
tracker supplies additional review candidates, not proof that a Debian
package and Summit include the same patches. A pin with no history in either
source fails the watch until a review with matching pins, file hashes and a
"coverage" evidence URL is recorded in library-reviews.json.

library-reviews.json records reviewed reports for precise source pins and
file hashes. Keep the original OSV response in the JSON artifact and link
the evidence in the table. An unrecognized input requires a fresh review.
OSV publishes records again every few days with nothing changed but the time:
a review holds while the report says the same ("content", content_of()), or
has the reviewed time ("modified").

  library-watch.py --airos-ci DIR [--cerbero DIR] [--json FILE] [--offline | --issues REPO]

Prints a Markdown report. With --issues (GH_TOKEN set, gh installed) it opens
or updates one issue per library with known vulnerabilities (label
"bundled-library"), closes those whose library no longer has any, and keeps
one summary issue with the whole table. Run nightly by
.github/workflows/library-watch.yml.
"""
import argparse
import glob
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
LABEL = "bundled-library"
SUMMARY_TITLE = "Bundled libraries: versions, known vulnerabilities and newer releases"

# Libraries pinned by version (not by a fork's tag): upstream repository and
# how a version is written as its tag. {v} as is, {v_} dots as underscores,
# {v-} dots as hyphens.
KNOWN = {
    "openssl": ("https://github.com/openssl/openssl", "openssl-{v}"),
    "curl": ("https://github.com/curl/curl", "curl-{v_}"),
    "nghttp2": ("https://github.com/nghttp2/nghttp2", "v{v}"),
    "nghttp3": ("https://github.com/ngtcp2/nghttp3", "v{v}"),
    "ngtcp2": ("https://github.com/ngtcp2/ngtcp2", "v{v}"),
    "icu": ("https://github.com/unicode-org/icu", "release-{v}"),
    "ffmpeg": ("https://github.com/FFmpeg/FFmpeg", "n{v}"),
    "libde265": ("https://github.com/strukturag/libde265", "v{v}"),
    "libheif": ("https://github.com/strukturag/libheif", "v{v}"),
    "libjxl": ("https://github.com/libjxl/libjxl", "v{v}"),
    "libzip": ("https://github.com/nih-at/libzip", "v{v}"),
    "libavif": ("https://github.com/AOMediaCodec/libavif", "v{v}"),
    "dav1d": ("https://github.com/videolan/dav1d", "{v}"),
    "lcms2": ("https://github.com/mm2/Little-CMS", "lcms{v}"),
    "woff2": ("https://github.com/google/woff2", "v{v}"),
    "libpng": ("https://github.com/pnggroup/libpng", "v{v}"),
    "libjpeg-turbo": ("https://github.com/libjpeg-turbo/libjpeg-turbo", "{v}"),
    "libwebp": ("https://github.com/webmproject/libwebp", "v{v}"),
    "harfbuzz": ("https://github.com/harfbuzz/harfbuzz", "{v}"),
    "freetype": ("https://github.com/freetype/freetype", "VER-{v-}"),
    "libxml2": ("https://github.com/GNOME/libxml2", "v{v}"),
    "libxslt": ("https://github.com/GNOME/libxslt", "v{v}"),
    "openjpeg": ("https://github.com/uclouvain/openjpeg", "v{v}"),
    "sqlite": ("https://github.com/sqlite/sqlite", "version-{v}"),
    "expat": ("https://github.com/libexpat/libexpat", "R_{v_}"),
    "zlib": ("https://github.com/madler/zlib", "v{v}"),
    "libpsl": ("https://github.com/rockdaboot/libpsl", "{v}"),
    "glib": ("https://github.com/GNOME/glib", "{v}"),
    "glib-networking": ("https://github.com/GNOME/glib-networking", "{v}"),
    "libsoup": ("https://github.com/GNOME/libsoup", "{v}"),
    "gstreamer-1.0": ("https://github.com/GStreamer/gstreamer", "{v}"),
    "libepoxy": ("https://github.com/anholt/libepoxy", "{v}"),
    "brotli": ("https://github.com/google/brotli", "v{v}"),
    "tor": ("https://gitlab.torproject.org/tpo/core/tor.git", "tor-{v}"),
    "libevent": ("https://github.com/libevent/libevent", "release-{v}-stable"),
    "highway": ("https://github.com/google/highway", "{v}"),
}
# Fork components that are not libraries of Summit's own (they are Summit's
# engine, GPU drivers built separately, or have no releases).
SKIP = {"webkit", "mesa-x86_64", "dawn", "lyrebird", "fontconfig", "freetype-system"}
# Forks Summit uses that their "used_by" does not name it in: the image's
# FFmpeg (Summit's media) and nghttp2 (curl's HTTP/2).
ALSO = {"ffmpeg", "nghttp2"}


def tag_for(template, version):
    return template.replace("{v_}", version.replace(".", "_")).replace("{v-}", version.replace(".", "-")).replace("{v}", version)


def version_key(text):
    return tuple(int(part) for part in re.findall(r"\d+", text))


def openssl4_pin(airos_ci, script):
    """What Summit's OpenSSL 4 is built from: the tarball and the patches on it.
    None (no review holds) if the script no longer says it this way."""
    tarball = re.search(r"^OPENSSL4_SHA256=([0-9a-f]{64})$", script, re.M)
    patches = re.search(r"^OPENSSL4_PATCHES=\$AIROS_CI/(\S+)$", script, re.M)
    try:
        digest = hashlib.sha256((Path(airos_ci) / patches.group(1)).read_bytes()).hexdigest()
        return f"sha256:{tarball.group(1)} patches sha256:{digest}"
    except (AttributeError, OSError):
        return None


def android_ffmpeg(build, staging, recipes):
    # Cerbero also has recipes for other clients. Its Android meta-package
    # pulls in gst-libav, but Summit selects its own GStreamer plugins (#1339).
    dependency = re.compile(r"\b(?:ffmpeg|gst-libav-1\.0|gst-android-1\.0)\b")
    return bool(dependency.search(build) or re.search(r"""["']libav["']""", staging)
                or any(dependency.search(recipe) for recipe in recipes))


def recipe_pin(path):
    # External recipe paths vary by runner. A changed recipe at the same
    # upstream version must invalidate its coverage review.
    return f"{Path(path).name} sha256:{hashlib.sha256(Path(path).read_bytes()).hexdigest()}"


def collect(airos_ci, cerbero):
    """[{name, version, tag, repo, where}]"""
    libraries = {}

    def add(name, version, where, tag=None, repo=None, pin=None):
        if not version or re.fullmatch(r"[0-9a-f]{40}", version):
            return  # a commit: no release to compare with
        known = KNOWN.get(name)
        repo = repo or (known[0] if known else None)
        if tag is None and known:
            tag = tag_for(known[1], version)
        key = (name, version)
        if key in libraries:
            libraries[key]["where"].append(where)
            libraries[key]["pins"].append(pin)
            return
        libraries[key] = {"name": name, "version": version, "tag": tag, "repo": repo, "where": [where], "pins": [pin]}

    forks = json.loads((Path(airos_ci) / "forks/forks.json").read_text())
    lock = json.loads((Path(airos_ci) / "forks/forks.lock.json").read_text())
    for component in forks["components"]:
        used = component.get("used_by", "")
        name = component["name"]
        if name in SKIP or not (re.search(r"summit", used, re.I) or name in ALSO):
            continue
        entry = lock.get(name, {})
        base = entry.get("base") or component.get("base")
        if not base:
            # "airos-0.4.9.18": a fork of a release without an upstream tag in the lock.
            match = re.match(r"airos-(\d[\w.]*)$", entry.get("branch", "") or "")
            if not match:
                continue
            add(name, match.group(1), f"airos-ci fork {name} ({used[:60]})")
            continue
        repo = entry.get("upstream") or (f"https://github.com/{component['github']}" if component.get("github") else None)
        version = re.sub(r"^(version-|v|VER-|R_|release-|openssl-|curl-|lcms|n)", "", base).replace("_", ".")
        if name == "freetype":
            version = version.replace("-", ".")
        add(name, version, f"airos-ci fork {name} ({used[:60]})", tag=base, repo=repo,
            pin=f"{entry.get('url')}@{entry.get('commit')}")
    for recipe in ("openssl", "curl", "nghttp2", "nghttp3", "ngtcp2"):
        path = os.path.join(airos_ci, "deps/recipes", recipe + ".sh")
        if os.path.exists(path):
            match = re.search(r"^VERSION=(\S+)", Path(path).read_text(), re.M)
            if match:
                location = f"airos-ci deps/recipes/{recipe}.sh (image)"
                if recipe in ("curl", "nghttp3", "ngtcp2"):
                    location += " and Summit's private build"
                add(recipe, match.group(1), location, pin=recipe_pin(path))
    # Summit's own OpenSSL 4 (ECH, #353): summit/build-deps.sh's OPENSSL4_URL.
    path = os.path.join(airos_ci, "summit/build-deps.sh")
    if os.path.exists(path):
        script = Path(path).read_text()
        match = re.search(r"^OPENSSL4_URL=\S*/openssl-(\d[\w.]*)\.tar", script, re.M)
        if match:
            add("openssl", match.group(1), "airos-ci summit/build-deps.sh (Summit's own OpenSSL, libssl.so.4)",
                pin=openssl4_pin(airos_ci, script))
    engine = Path(ROOT) / "engine"
    for name in ("icu", "libzip"):
        data = json.loads((engine / (name + ".lock.json")).read_text())
        add(name, data["version"], f"engine/{name}.lock.json")
    data = json.loads((engine / "ffmpeg-headers.lock.json").read_text())
    add("ffmpeg", data["version"], "engine/ffmpeg-headers.lock.json (headers Summit builds against)")
    for name, source in json.loads((engine / "image-codecs.lock.json").read_text())["sources"].items():
        if name.endswith("-patches"):
            continue
        add(name, source["version"], "engine/image-codecs.lock.json", pin="sha256:" + source["sha256"])
    android = os.path.join(ROOT, "tools/android")
    recipes = glob.glob(os.path.join(android, "cerbero-recipes/*.recipe"))
    if cerbero:
        skip = {os.path.basename(path) for path in recipes}
        # Cerbero's wpewebkit recipe depends on OpenJPEG. Summit builds
        # WebKit itself. Count the external recipe again if either the
        # explicit dependency or the GStreamer plugin returns (#505).
        with open(os.path.join(android, "build-deps.sh")) as build, \
                open(os.path.join(android, "cerbero-recipes/gst-plugins-bad-1.0.recipe")) as gst:
            disabled = any(line.lstrip().startswith("self.disable_plugin('openjpeg',") for line in gst)
            inputs = build.read()
            if "openjpeg" not in inputs and disabled:
                skip.add("openjpeg.recipe")
        if not android_ffmpeg(inputs, (Path(android) / "stage-engine.py").read_text(),
                              (Path(path).read_text() for path in recipes)):
            skip.add("ffmpeg.recipe")
        recipes += [path for path in glob.glob(os.path.join(cerbero, "recipes/*.recipe")) if os.path.basename(path) not in skip]
    for path in recipes:
        name = os.path.basename(path)[: -len(".recipe")]
        if name not in KNOWN:
            continue  # only the libraries the table knows (others are build tools or have no upstream tags)
        match = re.search(r"^\s*version\s*=\s*'([^']+)'", Path(path).read_text(), re.M)
        if match:
            if Path(path).parent == Path(android) / "cerbero-recipes":
                add(name, match.group(1), "Android: Summit's cerbero recipe", pin=os.path.relpath(path, ROOT))
            else:
                add(name, match.group(1), "Android: wpe-android-cerbero recipe", pin=recipe_pin(path))
    return sorted(libraries.values(), key=lambda item: (item["name"], version_key(item["version"])))


UPSTREAM = {
    **{name: f"https://gitlab.gnome.org/GNOME/{name}"
       for name in ("glib", "glib-networking", "libxml2", "libxslt", "libsoup")},
    "gstreamer-1.0": "https://gitlab.freedesktop.org/gstreamer/gstreamer",
    "ffmpeg": "https://git.ffmpeg.org/ffmpeg.git",
    "dav1d": "https://code.videolan.org/videolan/dav1d",
}
DEBIAN = {
    "glib": "glib2.0", "libsoup": "libsoup3", "gstreamer-1.0": "gstreamer1.0",
    "libjxl": "jpeg-xl", "libpng": "libpng1.6", "sqlite": "sqlite3", "openjpeg": "openjpeg2",
}
TRACKER = "https://security-tracker.debian.org/tracker/"


def osv(repo, tag=None):
    query = {"package": {"name": repo, "ecosystem": "GIT"}}
    if tag:
        query["version"] = tag
    request = urllib.request.Request("https://api.osv.dev/v1/query", method="POST",
                                     data=json.dumps(query).encode(),
                                     headers={"Content-Type": "application/json"})
    vulns = []
    try:
        while True:
            with urllib.request.urlopen(request, timeout=60) as response:
                answer = json.load(response)
            if not tag:
                # A package-only query is evidence of historical coverage.
                # Never attach its reports to the pinned release.
                return {"history": bool(answer.get("vulns"))}
            vulns += answer.get("vulns", [])
            token = answer.get("next_page_token")
            if not token:
                break
            request.data = json.dumps(dict(query, page_token=token)).encode()
    except Exception as error:  # noqa: BLE001: reported, the run goes on
        return {"error": str(error)}
    return {"vulns": [{"id": vuln["id"], "modified": vuln.get("modified"), "content": content_of(vuln),
                       "aliases": vuln.get("aliases", []), "summary": vuln.get("summary", "")[:120]}
                      for vuln in vulns]}


def content_of(vuln):
    """A digest of what a report says: its text, whether it was withdrawn, and
    the packages, versions and commits it affects. Not its times, references
    or the databases' own notes."""
    affected = [{key: entry[key] for key in ("package", "ranges", "versions") if key in entry} for entry in vuln.get("affected", [])]
    for entry in affected:
        entry["ranges"] = [{key: value for key, value in span.items() if key != "database_specific"} for span in entry.get("ranges", [])]
    said = {"summary": vuln.get("summary", ""), "details": vuln.get("details", ""), "withdrawn": bool(vuln.get("withdrawn")),
            "affected": affected}
    return hashlib.sha256(json.dumps(said, sort_keys=True, ensure_ascii=False).encode()).hexdigest()


TAGS = {}


def newest(repo, tag):
    """The newest upstream tag written like the pinned one (no release candidates)."""
    if not repo or not tag:
        return None
    if repo not in TAGS:
        try:
            output = subprocess.run(["git", "ls-remote", "--tags", "--refs", repo], capture_output=True, text=True, timeout=120,
                                    check=True).stdout
            TAGS[repo] = [line.split("refs/tags/", 1)[1] for line in output.splitlines() if "refs/tags/" in line]
        except Exception:  # noqa: BLE001
            TAGS[repo] = None
    if not TAGS[repo]:
        return None
    pattern = re.compile("^" + re.sub(r"\d+", r"\\d+", re.escape(tag)) + "$")
    candidates = [candidate for candidate in TAGS[repo] if pattern.match(candidate)]
    return max(candidates, key=version_key) if candidates else None


def upstream_version(text):
    # Strip epochs, repackaging suffixes and distribution revisions. An
    # unknown format must not be used to dismiss a possible match.
    match = re.match(r"^(?:[0-9]+:)?([0-9]+(?:[.][0-9]+)*)", text)
    return version_key(match.group(1)) if match else ()


def debian_candidates(records, version):
    """Prefer a distribution carrying the same upstream series as the pin.
    Keep same-version fixes for review since they can be Debian patches.
    """
    pin = upstream_version(version)
    for identifier, record in records.items():
        if not identifier.startswith("CVE-"):
            continue
        releases = record.get("releases", {})
        matching = {suite: entry for suite, entry in releases.items()
                    if any(upstream_version(v)[:2] == pin[:2] for v in entry.get("repositories", {}).values())}
        candidates = matching or ({"sid": releases["sid"]} if "sid" in releases else releases)
        evidence = {}
        for suite, release in candidates.items():
            fixed = release.get("fixed_version")
            if release.get("status") == "resolved":
                upstream = upstream_version(fixed or "")
                if fixed == "0" or (upstream and pin and upstream < pin):
                    continue
            evidence[suite] = f"fixed in {fixed}" if fixed else release.get("status", "unknown")
        if not evidence:
            continue
        state = ", ".join(f"{key} {value}" for key, value in sorted(evidence.items()))
        description = record.get("description", "")
        summary = f"Debian ({state}), verify against the upstream pin. " + description[:120]
        content = json.dumps([description, evidence], sort_keys=True)
        yield {"id": identifier, "aliases": [], "source": "Debian", "summary": summary,
               "content": hashlib.sha256(content.encode()).hexdigest()}


def check_sources(item, tracker, tracker_error=None):
    name = item["name"]
    packages = [DEBIAN.get(name, name)]
    if name == "libsoup":
        packages.append("libsoup")  # The source package changed name in unstable.
    candidates = {}
    for package in packages:
        for entry in debian_candidates(tracker.get(package, {}), item["version"]):
            candidates.setdefault(entry["id"], entry)
    history = any(tracker.get(package) for package in packages)
    item["debian"] = {"packages": packages, "history": history, "vulns": list(candidates.values())}
    errors = [tracker_error] if tracker_error else []
    repos = dict.fromkeys(repo for repo in (item.get("repo"), UPSTREAM.get(name)) if repo)
    tags = [item["tag"]] if item.get("tag") else []
    if name == "icu":
        tags.extend(tag_for(t, item["version"]) for t in ("release-{v-}", "release-{v}"))
    reports = {}
    checked = []
    for repo in repos:
        for tag in dict.fromkeys(tags):
            result = osv(repo, tag)
            checked.append({"repo": repo, "tag": tag, **result})
            if "error" in result:
                errors.append(f"OSV {repo} {tag}: {result['error']}")
            for report in result.get("vulns", []):
                reports[report["id"]] = report
    covered = bool(history or reports)
    if not covered:
        for repo in repos:
            result = osv(repo)
            checked.append({"repo": repo, **result})
            if "error" in result:
                errors.append(f"OSV {repo}: {result['error']}")
            if result.get("history"):
                covered = True
                break
    item["osv"] = {"queries": checked, "vulns": list(reports.values())}
    item["covered"] = covered
    item["errors"] = errors


def reports_for(item):
    reports = (item.get("osv") or {}).get("vulns", [])
    known = {key for report in reports for key in [report["id"], *report.get("aliases", [])]}
    return reports + [v for v in item.get("debian", {}).get("vulns", []) if v["id"] not in known]


def incomplete(item):
    return (bool(item.get("errors")) or "vulns" not in (item.get("osv") or {})
            or (item.get("covered") is False and not item.get("coverage_review")))


def apply_reviews(libraries):
    reviews = json.loads((Path(ROOT) / "tools/security/library-reviews.json").read_text())
    # A patch mentioning a CVE is a lead for a reviewer, not proof that
    # every build includes the fix. Suppress only with exact evidence below.
    patches = {}
    for patch in (Path(ROOT) / "tools/android/cerbero-recipes").glob("*/*.patch"):
        for cve in set(re.findall(r"CVE-[0-9]{4}-[0-9]+", patch.read_text(errors="replace"), re.I)):
            patches.setdefault(cve.upper(), []).append(str(patch.relative_to(ROOT)))
    for item in libraries:
        for report in reports_for(item):
            matches = {p for key in [report["id"], *report.get("aliases", [])] for p in patches.get(key, [])}
            if matches:
                report["patches"] = sorted(matches)
        item.pop("reviewed", None)
        item.pop("coverage_review", None)
        review = reviews.get(item["name"])
        if not review or item["tag"] != review["tag"] or not all(item["pins"]):
            continue
        if sorted(item["pins"]) != sorted(review["pins"]):
            continue
        try:
            if any(hashlib.sha256((Path(ROOT) / path).read_bytes()).hexdigest() != digest
                   for path, digest in review["files"].items()):
                continue
        except OSError:
            continue
        # Open-ended OSV ranges can outlive a verified upstream resolution.
        # A later correction or reopening must always come back for review.
        matched = {}
        if review.get("coverage") and item.get("covered") is False:
            item["coverage_review"] = review["coverage"]
        for report in reports_for(item):
            evidence = review.get("reports", {}).get(report["id"])
            if evidence and ((report.get("modified") and report["modified"] == evidence.get("modified"))
                             or (report.get("content") and report["content"] == evidence.get("content"))):
                matched[report["id"]] = evidence["url"]
        if matched:
            item["reviewed"] = matched


def outstanding(item):
    return [v for v in reports_for(item) if v["id"] not in item.get("reviewed", {})]


def report(libraries):
    lines = ["| Library | Pinned | Newest upstream | Reports for review | Where |", "|---|---|---|---|---|"]
    for item in libraries:
        found = item.get("osv") or {}
        if "osv" not in item:
            vulns = "not checked (offline)"
        elif "error" in found:
            vulns = "OSV error"
        elif item.get("covered") is False:
            vulns = "**not covered**"
            if item.get("coverage_review"):
                vulns += f" ([review]({item['coverage_review']}))"
        elif pending := outstanding(item):
            debian = sum(v.get("source") == "Debian" for v in pending)
            vulns = f"**{len(pending) - debian} OSV, {debian} Debian candidates** "
            vulns += ", ".join(vuln["id"] for vuln in pending[:6]) + (" …" if len(pending) > 6 else "")
        elif item.get("reviewed"):
            vulns = "no outstanding reports"
        else:
            vulns = "no matching reports"
        if item.get("errors"):
            vulns += "<br>**incomplete check**"
        if item.get("reviewed"):
            vulns += "<br>Reviewed " + ", ".join(f"[{key}]({url})" for key, url in item["reviewed"].items())
        latest = item.get("newest") or "?"
        if item.get("newest") and item.get("tag") and version_key(item["newest"]) > version_key(item["tag"]):
            latest = f"**{latest}**"
        lines.append(f"| {item['name']} | {item['tag'] or item['version']} | {latest} | {vulns} | {'; '.join(item['where'])} |")
    return "\n".join(lines)


def gh(*args, input_text=None):
    return subprocess.run(["gh", *args], capture_output=True, text=True, check=True, input=input_text).stdout


def sync_issues(repo, libraries, table):
    subprocess.run(["gh", "label", "create", LABEL, "-R", repo, "--color", "B60205", "--description",
                    "A library Summit bundles has known vulnerabilities (#460)"], capture_output=True, text=True)
    existing = json.loads(gh("issue", "list", "-R", repo, "--label", LABEL, "--state", "all", "--limit", "200",
                             "--json", "number,title,state,body"))
    by_title = {issue["title"]: issue for issue in existing}
    # One issue can cover several builds with different versions. A clean
    # or reviewed result for one version cannot close another's report.
    groups = {}
    for item in libraries:
        groups.setdefault(item["name"], []).append(item)
    for name, versions in groups.items():
        title = f"Bundled library {name}: known vulnerabilities"
        issue = by_title.get(title)
        sections = []
        for item in versions:
            # A distribution fix is a review candidate in the summary and
            # artifact. Only OSV tag matches open a known-vulnerability issue.
            vulns = [v for v in outstanding(item) if v.get("source") != "Debian"]
            if not vulns:
                continue
            sections.append(
                f"Summit bundles **{name} {item['tag']}** ({'; '.join(item['where'])}). "
                f"{len(vulns)} OSV reports for this tag still need review. "
                f"Newest upstream release: {item.get('newest') or 'unknown'}.\n\n"
                + "\n".join(f"- [{vuln['id']}](https://osv.dev/vulnerability/{vuln['id']})"
                            + (f" ({', '.join(vuln['aliases'][:3])})" if vuln["aliases"] else "")
                            + (f": {vuln['summary']}" if vuln["summary"] else "")
                            + (" — check " + ", ".join(vuln["patches"]) if vuln.get("patches") else "")
                            for vuln in vulns[:60])
                + ("\n- …" if len(vulns) > 60 else ""))
        if not sections:
            if issue and issue["state"] == "OPEN" and not any(incomplete(v) for v in versions):
                gh("issue", "close", str(issue["number"]), "-R", repo, "-c",
                   f"No outstanding OSV reports for the checked {name} pins. "
                   "The bundled libraries summary links any reviewed reports.")
            continue
        body = ("\n\n".join(sections)
                + "\n\nOpened and updated by tools/security/library-watch.py (.github/workflows/library-watch.yml, #460).")
        if not issue:
            gh("issue", "create", "-R", repo, "--title", title, "--label", LABEL, "--body-file", "-", input_text=body)
        elif issue["body"].strip() != body.strip() or issue["state"] != "OPEN":
            if issue["state"] != "OPEN":
                gh("issue", "reopen", str(issue["number"]), "-R", repo)
            gh("issue", "edit", str(issue["number"]), "-R", repo, "--body-file", "-", input_text=body)
    summary = ("The libraries Summit bundles, their pinned versions, OSV matches and Debian source package candidates for review, "
               "and the newest upstream release (bold: newer than the pin). See libraries.json in the workflow "
               "artifact for Debian fix versions and possible patch matches. Updated nightly by tools/security/library-watch.py "
               "(#460); one issue per library with known vulnerabilities carries the label `bundled-library`.\n\n" + table)
    issue = by_title.get(SUMMARY_TITLE)
    if not issue:
        gh("issue", "create", "-R", repo, "--title", SUMMARY_TITLE, "--label", LABEL, "--body-file", "-", input_text=summary)
    elif issue["body"].strip() != summary.strip():
        gh("issue", "edit", str(issue["number"]), "-R", repo, "--body-file", "-", input_text=summary)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--airos-ci", required=True)
    parser.add_argument("--cerbero")
    parser.add_argument("--json")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--issues", metavar="OWNER/REPO")
    mode.add_argument("--offline", action="store_true", help="only list the pinned versions")
    options = parser.parse_args()
    libraries = collect(options.airos_ci, options.cerbero)
    if not options.offline:
        tracker, error = {}, None
        try:
            with urllib.request.urlopen(TRACKER + "data/json", timeout=120) as response:
                tracker = json.load(response)
            if not isinstance(tracker, dict) or not tracker:
                raise ValueError("empty or invalid tracker")
        except (OSError, ValueError) as exc:
            tracker, error = {}, f"Debian tracker: {exc}"
        for item in libraries:
            check_sources(item, tracker, error)
            item["newest"] = newest(item["repo"], item["tag"])
        apply_reviews(libraries)
    table = report(libraries)
    print(table)
    if options.json:
        Path(options.json).write_text(json.dumps(libraries, indent=1))
    if options.issues:
        sync_issues(options.issues, libraries, table)
    if not options.offline:
        for item in libraries:
            for error in item["errors"]:
                print(f"{item['name']}: {error}", file=sys.stderr)
            if item.get("covered") is False and not item.get("coverage_review"):
                print(f"{item['name']} {item['tag']}: no OSV or Debian history. "
                      "Review these pins in tools/security/library-reviews.json.", file=sys.stderr)
        return int(any(incomplete(item) for item in libraries))


if __name__ == "__main__":
    sys.exit(main())
