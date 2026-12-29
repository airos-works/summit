#!/usr/bin/env python3
"""The engine has every function of Summit's own (webkit_summit_*, wpe_summit_*)
that the applications for Linux and Android call, and exports it on that
platform. Nothing else notices before a package is linked or started: the
engine and the application are built apart, and f6c4eee3a left a function that
GNOME and KDE call inside "#if OS(ANDROID)" (#915).

Reads the engine's patch, not its sources: all of these functions are in lines
it adds. An #if that stands in WebKit's own lines outside a hunk isn't seen,
and neither is whether the build compiles the file. Fails with the name, the
platform, and what stands around the function.

test_engine_functions.py [SUMMIT-FOLDER [PATCH]]"""
import pathlib
import re
import sys

NAME = re.compile(r'\b(?:webkit|wpe)_summit_[a-z0-9_]*[a-z0-9]\b(?!_)')
EXPORT = re.compile(r'\b\w+_(?:API|EXPORT)\b|visibility\("default"\)')
DIRECTIVE = re.compile(r'\s*#\s*(if|ifdef|ifndef|elif|else|endif)\b(.*)')
CODE = {'.c', '.cc', '.cpp', '.h'}
OTHERS = {'PLATFORM(GTK)', 'PLATFORM(HAIKU)', 'PLATFORM(WIN)', 'PLATFORM(COCOA)', 'PLATFORM(MAC)', 'PLATFORM(IOS_FAMILY)',
    'OS(WINDOWS)', 'OS(HAIKU)', 'OS(DARWIN)', 'OS(MACOS)'}
# What is known of each platform; any other condition counts as met.
PLATFORMS = {
    'Linux': ('linux', {'PLATFORM(WPE)', 'OS(LINUX)', 'OS(UNIX)', 'USE(SUMMIT)'}, OTHERS | {'OS(ANDROID)'}),
    'Android': ('android', {'PLATFORM(WPE)', 'OS(LINUX)', 'OS(UNIX)', 'OS(ANDROID)', 'USE(SUMMIT)'}, OTHERS),
}


def without_comments(text):
    """The text without its comments, line by line as it was; strings stay."""
    keep = lambda m: m[0] if m[0][0] in '"\'' else re.sub(r'[^\n]', ' ', m[0])
    return re.sub(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|//[^\n]*|/\*.*?\*/', keep, text, flags=re.S)


def met(condition, yes, no):
    """True, False, or None for a condition that isn't known here."""
    tokens = re.findall(r'[A-Za-z_]\w*\s*\([^()]*\)|&&|\|\||[()!]|[A-Za-z_]\w*|\S+', condition)
    tokens = [re.sub(r'\s', '', t) for t in tokens]
    at = 0

    def one():
        nonlocal at
        token = tokens[at] if at < len(tokens) else ''
        at += 1
        if token == '!':
            value = one()
            return None if value is None else not value
        if token == '(':
            value = either()
            at += 1
            return value
        return True if token in yes else False if token in no else None

    def both():
        nonlocal at
        value = one()
        while at < len(tokens) and tokens[at] == '&&':
            at += 1
            other = one()
            value = False if False in (value, other) else None if None in (value, other) else True
        return value

    def either():
        nonlocal at
        value = both()
        while at < len(tokens) and tokens[at] == '||':
            at += 1
            other = both()
            value = True if True in (value, other) else None if None in (value, other) else False
        return value

    value = either()
    return value if at >= len(tokens) else None


def engine_functions(patch):
    """{name: [(file, defined, exported, conditions)]} of the patched files. A
    condition is the list of (text, wanted) of one #if and its #elif, #else."""
    found = {}
    for part in re.split(r'^diff --git ', patch, flags=re.M)[1:]:
        file = re.match(r'a/(\S+)', part)[1]
        if not file.endswith(('.cpp', '.c', '.cc', '.h', '.in')):
            continue
        for hunk in re.split(r'^@@ .*$', part, flags=re.M)[1:]:
            text = without_comments('\n'.join(l[1:] for l in hunk.split('\n') if l[:1] in ('+', ' ')))
            stack, lines = [], text.split('\n')
            for number, line in enumerate(lines):
                directive = DIRECTIVE.match(line)
                if directive:
                    kind, rest = directive[1], directive[2].strip()
                    if kind.startswith('if'):
                        stack.append([(rest if kind == 'if' else 'defined ' + rest, True)])
                    elif kind == 'endif':
                        del stack[-1:]
                    elif stack:
                        before = [(c, False) for c, _ in stack[-1]]
                        stack[-1] = before + ([(rest, True)] if kind == 'elif' else [])
                    continue
                for name in NAME.finditer(line):
                    head = line[:name.start()]
                    # A declaration or definition: a type before the name, a bracket after it.
                    if not re.match(r'(?:extern "C" |[A-Za-z_])', line) or not re.search(r'[\w*&>)]\s*$|\*$', head) \
                        or re.search(r'[=(,]|\breturn\b', re.sub(r'__attribute__\(\(.*?\)\)|\(\s*\*?\s*$', '', head)) \
                        or not re.match(r'\s*\(', line[name.end():]):
                        continue
                    end = re.search(r'[;{]', '\n'.join([line[name.end():]] + lines[number + 1:number + 12]))
                    found.setdefault(name[0], []).append((file, bool(end) and end[0] == '{', bool(EXPORT.search(head)), [list(s) for s in stack]))
    return found


def there(conditions, yes, no):
    """No condition around it is known to fail."""
    for branch in conditions:
        for text, wanted in branch:
            value = met(text, yes, no)
            if value is not None and value != wanted:
                return False
    return True


def called(folder):
    """{name: file} of what the code of an application names."""
    names = {}
    for path in sorted(folder.rglob('*')):
        if path.suffix in CODE and path.is_file():
            text = without_comments(path.read_text(encoding='utf-8', errors='replace'))
            for name in NAME.finditer(text):
                names.setdefault(name[0], path)
    return names


def failures(root, patch):
    functions = engine_functions(patch)
    out = []
    for platform, (folder, yes, no) in PLATFORMS.items():
        names = called(root / folder)
        if len(names) < 10:
            out.append(f'{platform}: only {len(names)} functions found in {folder}/, the search is broken')
        for name, path in sorted(names.items()):
            places = functions.get(name, [])
            here = [p for p in places if there(p[3], yes, no)]
            if any(p[1] for p in here) and any(p[2] for p in here):
                continue
            around = '; '.join(sorted({p[0] + ': ' + (' and '.join(('' if w else 'not ') + c for b in p[3] for c, w in b) or 'no condition')
                for p in places if p[1]})) or 'no definition in the engine'
            why = 'not exported' if any(p[1] for p in here) else 'not compiled'
            out.append(f'{platform}: {name} ({path.relative_to(root)}) is {why} in the engine [{around}]')
    return out


def self_test():
    yes, no = PLATFORMS['Linux'][1:]
    for text, want in (('OS(ANDROID) && USE(SUMMIT)', False), ('!OS(ANDROID)', True), ('PLATFORM(GTK) || PLATFORM(WPE)', True),
        ('!PLATFORM(HAIKU) && ENABLE(X)', None), ('(OS(ANDROID) || PLATFORM(HAIKU)) && ENABLE(X)', False), ('defined(X)', None)):
        assert met(text, yes, no) is want, text
    patch = ('diff --git a/x.cpp b/x.cpp\n@@ -1 +1,9 @@\n+#if OS(ANDROID)\n+WEBKIT_API void webkit_summit_a(int)\n+{\n+}\n+#else\n'
        '+extern "C" WEBKIT_API int* webkit_summit_b(int);\n+int* webkit_summit_b(int x)\n+{\n+    webkit_summit_c(x);\n+}\n+#endif\n')
    functions = engine_functions(patch)
    assert set(functions) == {'webkit_summit_a', 'webkit_summit_b'}, functions
    assert not there(functions['webkit_summit_a'][0][3], yes, no) and there(functions['webkit_summit_b'][1][3], yes, no)
    assert [p[1:3] for p in functions['webkit_summit_b']] == [(False, True), (True, False)]


if __name__ == '__main__':
    self_test()
    root = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path(__file__).resolve().parent.parent
    file = pathlib.Path(sys.argv[2]) if len(sys.argv) > 2 else root / 'engine/patches/0001-haiku-port.patch'
    wrong = failures(root, file.read_text(encoding='utf-8', errors='replace'))
    print('\n'.join(wrong) if wrong else 'every engine function that Linux and Android call is there')
    sys.exit(bool(wrong))
