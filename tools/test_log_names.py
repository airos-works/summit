#!/usr/bin/env python3
"""Every text in Summit's messages is marked as a name or as plain words
(src/core/LogText.h):

    log::Site(x), log::Address(x), log::Private(x)
                        a name: written with SUMMIT_LOG_NAMES=1
    log::Plain(x)       plain words: always written
    "literal", or a choice (?:) between these

Numbers need nothing. Fails with the place of each text that is not marked.
"""
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FOLDERS = ("linux", "src/core")
SKIP = ("linux/tools/", "linux/tests/", "src/core/LogText")
CALLS = re.compile(r"(?<![\w:.>])(?:std::)?(g_message|g_warning|g_info|g_debug|g_critical|g_error|g_print|g_printerr|"
                   r"fprintf|qDebug|qInfo|qWarning|qCritical|qFatal|syslog)\s*\(")
STREAMS = re.compile(r"std::(cerr|clog)\b|\bperror\s*\(|\bq(Debug|Info|Warning|Critical)\s*\(\s*\)")
MARKED = re.compile(r"^(?:summit::)?log::(Site|Address|Private|Plain)\s*\(")
FORMAT = re.compile(r"%(?:%|[-+ #0]*(?:\*|\d+)?(?:\.(\*|\d+))?(hh|h|ll|l|z|j|t|L)?([a-zA-Z]))")


def end_of(text, start):
    """The index of the parenthesis that closes the one before start."""
    depth, i, quote = 1, start, None
    while i < len(text):
        c = text[i]
        if quote:
            if c == "\\":
                i += 1
            elif c == quote:
                quote = None
        elif c == '"' or (c == "'" and not text[i - 1].isalnum()):
            quote = c
        elif c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
            if not depth:
                return i
        i += 1
    raise ValueError("no end")


def split(text, separators):
    """text cut at the separators outside brackets and quotes."""
    parts, last, i, depth, quote = [], 0, 0, 0, None
    while i < len(text):
        c = text[i]
        if quote:
            if c == "\\":
                i += 1
            elif c == quote:
                quote = None
        elif c == '"' or (c == "'" and not (i and text[i - 1].isalnum())):
            quote = c
        elif c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
        elif not depth and c in separators and text[i:i + 2] != "::" and text[i - 1:i + 1] != "::":
            parts.append((text[last:i], c))
            last = i + 1
        i += 1
    parts.append((text[last:], ""))
    return parts


def is_literal(text):
    return bool(re.fullmatch(r'(?:\s*"(?:[^"\\]|\\.)*"\s*|\s*G_G?U?INT\w+\s*|\s*PRI\w+\s*)+', text)) and '"' in text


def is_marked(text):
    text = text.strip()
    if is_literal(text):
        return True
    choice = split(text, "?")
    if len(choice) > 1:
        rest = text[len(choice[0][0]) + 1:]
        depth, seen = 0, 0
        for part, separator in split(rest, "?:"):
            seen += len(part) + 1
            if separator == "?":
                depth += 1
            elif separator == ":":
                if not depth:
                    return is_marked(rest[:seen - 1]) and is_marked(rest[seen:])
                depth -= 1
        return False
    if match := MARKED.match(text):
        return end_of(text, match.end()) == len(text) - 1
    if text.startswith("(") and end_of(text, 1) == len(text) - 1:
        return is_marked(text[1:-1])
    return False


def faults(name, text):
    code = re.sub(r"//[^\n]*", lambda m: " " * len(m[0]) if text.count('"', text.rfind("\n", 0, m.start()) + 1, m.start()) % 2 == 0 else m[0], text)
    for match in STREAMS.finditer(code):
        yield code.count("\n", 0, match.start()) + 1, "a stream: use a message with a format", match[0]
    for match in CALLS.finditer(code):
        line = code.count("\n", 0, match.start()) + 1
        arguments = [part.strip() for part, _ in split(code[match.end():end_of(code, match.end())], ",")]
        if match[1] == "fprintf":
            if arguments[0] != "stderr":
                continue
            arguments = arguments[1:]
        elif match[1] == "syslog":
            arguments = arguments[1:]
        if not arguments or arguments == [""]:
            continue
        if not is_literal(arguments[0]):
            yield line, "the format is not a literal", arguments[0]
            continue
        given = arguments[1:]
        # G_GUINT64_FORMAT and its like stand for one number.
        form = re.sub(r'"\s*(?:G_G?U?INT\w+|PRI\w+)\s*"?', "d", arguments[0])
        for spec in FORMAT.finditer(form):
            if spec[0] == "%%":
                continue
            if "*" in spec[0] and given:
                given.pop(0)
            if not given:
                yield line, "fewer texts than the format names", arguments[0]
                break
            value = given.pop(0)
            if spec[3] == "s" and not is_marked(value):
                yield line, "not marked", value


def check_itself():
    good = ['g_message("a %s", log::Site(x));', 'g_message("a %d %s", n, b ? "x" : "y");', 'fprintf(file, "%s", x);',
            'g_warning("a %s%s", e.empty() ? "" : ": ", log::Plain(f(a, b)));', 'g_message("%" G_GUINT64_FORMAT " %s", id, "x");',
            'g_message("%s", a ? "b" : c ? log::Address(d) : "e");', 'printf("%s", x);']
    bad = ['g_message("a %s", x.c_str());', 'g_message("a %s", b ? x : "y");', 'fprintf(stderr, "%d %s\\n", n, log::Site(x).c_str());',
           'g_message(text);', 'std::cerr << x;', 'g_message("%.*s", 3, x);', 'g_message("%s", log::Site(x) + y);']
    for text in good:
        assert not list(faults("", text)), text
    for text in bad:
        assert list(faults("", text)), text


def main():
    check_itself()
    files = subprocess.run(["git", "ls-files", *FOLDERS], cwd=ROOT, capture_output=True, text=True).stdout.split()
    if not files:  # An export without git.
        files = [p.relative_to(ROOT).as_posix() for folder in FOLDERS for p in (ROOT / folder).rglob("*")]
    files = [f for f in files if f.endswith((".cpp", ".h", ".c", ".cc")) and not f.startswith(SKIP)]
    assert len(files) > 100, "the sources were not found"
    found = 0
    for name in files:
        for line, what, value in faults(name, (ROOT / name).read_text(errors="replace")):
            print(f"{name}:{line}: {what}: {' '.join(value.split())}")
            found += 1
    if found:
        print(f"{found} texts in messages are not marked (see src/core/LogText.h)")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
