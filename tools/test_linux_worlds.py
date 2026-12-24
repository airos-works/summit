#!/usr/bin/env python3
"""A named script world of Summit for Linux is kept by HeldWorld()
(linux/common/WorldScripts.h) wherever a script is evaluated in it: the engine
drops a named world nothing holds, with all its scripts left there, so the
next call would get an empty one. Fails with the file and line of a call that
names a world without it."""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
# Where the world stands among the arguments.
CALLS = {'webkit_web_view_evaluate_javascript': 3, 'webkit_web_view_call_async_javascript_function': 4}
CALL = re.compile(r'\b(' + '|'.join(CALLS) + r')\(')


def arguments(text, at):
    """The arguments of the call whose bracket opens before `at`, with their places."""
    found, start, depth, quote = [], at, 0, ''
    while at < len(text):
        c = text[at]
        if quote:
            if c == '\\':
                at += 1
            elif c == quote:
                quote = ''
        elif c in '"\'':
            quote = c
        elif c in '([{':
            depth += 1
        elif c in ')]}' and depth:
            depth -= 1
        elif c == ')' or (c == ',' and not depth):
            found.append((start, at))
            start = at + 1
            if c == ')':
                break
        at += 1
    return found


failures = []
held = 0
for path in sorted((ROOT / 'linux').rglob('*')):
    if path.suffix not in ('.cpp', '.h'):
        continue
    text = path.read_text(encoding='utf-8')
    for call in CALL.finditer(text):
        found = arguments(text, call.end())
        if len(found) <= CALLS[call.group(1)]:
            continue  # named in a comment
        start, end = found[CALLS[call.group(1)]]
        world = text[start:end].strip()
        if world.startswith('HeldWorld('):
            held += 1
        elif world != 'nullptr':
            line = text.count('\n', 0, call.start()) + 1
            failures.append(f'{path.relative_to(ROOT)}:{line}: the world {world} is not kept: HeldWorld({world})')
if not held:
    failures.append('no call in a named world was found')
print('\n'.join(failures) or f'{held} calls in named worlds, all kept')
sys.exit(bool(failures))
