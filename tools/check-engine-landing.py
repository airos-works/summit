#!/usr/bin/env python3
"""Show what a landing changes in the patched engine, and warn if it undoes earlier work.

    git fetch
    tools/check-engine-landing.py                              the working tree against origin/main
    tools/check-engine-landing.py --ref HEAD                   a commit against origin/main
    tools/check-engine-landing.py --base origin/engine-next    against another branch
    tools/check-engine-landing.py --undoes COMMIT              that landing is undone on purpose

An engine patch is one file that every landing writes anew. If it is written from
an engine tree that lacks the last landings, their changes are gone: git reports
no conflict, and the patch still applies. So this compares each engine file's
part of the patches with the one on the base branch, and with those of the
landings before it:

    WARNING ... goes back      the file is as it was before some landings
    WARNING ... loses all      nothing is left of what a landing did in the file
    note                       some of a landing's lines are gone (normal when code
                               is changed again; read them if you did not mean it)

It exits with 1 if there is a warning that --undoes does not name. It reads only
this repository: no WebKit clone, nothing compiled. A line that only moved within
its file counts as kept.
"""
import argparse
import collections
import concurrent.futures
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
PATCHES = ('engine/patches', 'engine/windows')
FEWEST = 3  # lines a landing must have had in a file before "loses all" is a warning

Part = collections.namedtuple('Part', 'text key added removed')
NOTHING = Part(b'', (), collections.Counter(), collections.Counter())  # the file as upstream has it


def git(*arguments):
    return subprocess.run(['git', '-C', str(ROOT), *arguments], check=True, stdout=subprocess.PIPE).stdout


def patch_names(ref):
    if not ref:
        return {str(path.relative_to(ROOT)) for folder in PATCHES for path in (ROOT / folder).glob('*.patch')}
    names = git('ls-tree', '--name-only', ref, *(f'{folder}/' for folder in PATCHES)).decode().split('\n')
    return {name for name in names if name.endswith('.patch')}


def read(ref, name):
    if ref:
        shown = subprocess.run(['git', '-C', str(ROOT), 'show', f'{ref}:{name}'], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        return b'' if shown.returncode else shown.stdout
    path = ROOT / name
    return path.read_bytes() if path.exists() else b''


def sections(patch):
    """The text of each file's part, by the file's name after the patch."""
    found = {}
    for text in (b'\n' + patch).split(b'\ndiff --git ')[1:]:
        header = text.split(b'\n', 1)[0]
        found[header.rsplit(b' b/', 1)[-1].rstrip(b'"').decode(errors='replace')] = text
    return found


def parse(text):
    if text is None:
        return NOTHING
    added, removed, key, hunks, binary = collections.Counter(), collections.Counter(), [], False, False
    for line in text.split(b'\n')[1:]:
        if line.startswith((b'@@', b'GIT binary patch')):
            hunks, binary = True, line.startswith(b'GIT')
        elif not hunks:
            if not line.startswith((b'index ', b'--- ', b'+++ ')):
                key.append(line)  # a new or deleted file, a mode, a rename
        elif binary:
            key.append(line)
        elif line[:1] in (b'+', b'-'):
            key.append(line)
            (added if line[:1] == b'+' else removed)[line[1:].strip()] += 1
    # Hunks and context move with the lines around them; what the patch does is only this.
    return Part(re.sub(rb'^index .*$', b'', text, flags=re.M).rstrip(), tuple(key), added, removed)


def telling(lines):
    """Without the lines that are in every file: braces, #endif, blank ones."""
    return collections.Counter({line: count for line, count in lines.items()
                                if len(re.sub(rb'\W', b'', line)) >= 4 and line not in (b'#endif', b'#else', b'break;', b'return;', b'public:', b'private:')})


def size(lines):
    return sum(lines.values())


def past(base, name, files, limit):
    """For each file its parts on the base branch, oldest first, with the landing that made each."""
    commits = git('log', f'-{limit}', '--format=%H', base, '--', name).decode().split()[::-1]
    history = {file: [] for file in files}
    seen = {}

    def wanted(commit):
        parts = sections(read(commit, name))
        return {file: parts.get(file) for file in files}
    with concurrent.futures.ThreadPoolExecutor(8) as readers:
        states = list(readers.map(wanted, commits))
    for commit, parts in zip(commits, states):
        for file in files:
            text = parts[file]
            if history[file] and seen[file] == text:
                continue
            seen[file] = text
            part = parse(text)
            if not history[file] or history[file][-1][1].key != part.key:
                history[file].append((commit, part))
    return history


def compare(old, new, history):
    """(undone landings, the landing whose state is back), {landing: its lost lines}, {landing: all lost?}"""
    back = next((index for index in range(len(history) - 2, -1, -1) if history[index][1].key == new.key), None)
    # Before the first landing seen here, the file may have been as upstream has it.
    undone, since = ([commit for commit, _ in history[back + 1:]], history[back][0][:8] + (' or before' if not back else '')) if back is not None else ([], None)
    if back is None and new.key == NOTHING.key and history:
        undone = [commit for commit, _ in history]
    lost, whole = {}, {}
    left_added, left_removed = old.added - new.added, old.removed - new.removed
    for index in range(len(history) - 1, 0, -1):
        commit, part = history[index]
        before = history[index - 1][1]
        # What the landing did here and the base still has; and what of it the new patch lacks.
        did_added, did_removed = telling((part.added - before.added) & old.added), telling((part.removed - before.removed) & old.removed)
        gone_added, gone_removed = did_added & left_added, did_removed & left_removed
        left_added, left_removed = left_added - gone_added, left_removed - gone_removed
        if gone_added or gone_removed:
            lost[commit] = (size(gone_added) + size(gone_removed), size(did_added) + size(did_removed))
            whole[commit] = lost[commit][0] == lost[commit][1] >= FEWEST
    return undone, since, lost, whole


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--base', default='origin/main', help='the branch the landing goes to (origin/main)')
    parser.add_argument('--ref', help='the commit to land, instead of the working tree')
    parser.add_argument('--undoes', action='append', default=[], metavar='COMMIT', help='a landing that is undone on purpose; can be repeated')
    parser.add_argument('--landings', type=int, default=150, help='how many landings of each patch to look back (150)')
    arguments = parser.parse_args()
    base = git('rev-parse', '--verify', f'{arguments.base}^{{commit}}').decode().strip()
    meant = {git('rev-parse', '--verify', f'{commit}^{{commit}}').decode().strip() for commit in arguments.undoes}
    tip = arguments.ref or 'HEAD'
    if subprocess.run(['git', '-C', str(ROOT), 'merge-base', '--is-ancestor', base, tip]).returncode:
        sys.exit(f'{tip} is not on top of {arguments.base} ({base[:8]}): rebase first, then make the patch again.')
    title = lambda commit: git('log', '-1', '--format=%h %s', '--abbrev=8', commit).decode().strip()
    print(f'From {arguments.base}, {title(base)}\nto   {title(arguments.ref) if arguments.ref else "the working tree"}\n')
    differ, warnings, notes, blamed = 0, [], [], collections.Counter()
    for name in sorted(patch_names(base) | patch_names(arguments.ref)):
        before, after = read(base, name), read(arguments.ref, name)
        if before == after:
            continue
        old_parts, new_parts = sections(before), sections(after)
        changed = {}
        for file in sorted(set(old_parts) | set(new_parts)):
            if old_parts.get(file) != new_parts.get(file):
                old, new = parse(old_parts.get(file)), parse(new_parts.get(file))
                if old.text != new.text:
                    changed[file] = (old, new)
        differ += len(changed)
        print(f'{name}: {len(changed)} engine files differ')
        history = past(base, name, list(changed), arguments.landings)
        for file, (old, new) in changed.items():
            more, less = size(new.added - old.added) + size(new.removed - old.removed), size(old.added - new.added) + size(old.removed - new.removed)
            state = 'new in the patch' if old is NOTHING else 'no longer in the patch' if new is NOTHING else ''
            print(f'  {file}  +{more} -{less}  {state}'.rstrip())
            if old.key == new.key:
                continue
            undone, since, lost, whole = compare(old, new, history[file])
            if undone:
                what = f'goes back to its state after {since}' if since else 'goes back to upstream\'s state'
                (notes if set(undone) <= meant else warnings).append(f'{file} {what}, without {", ".join(commit[:8] for commit in undone)}')
                blamed.update(set(undone) - meant)
            for commit, (gone, had) in lost.items():
                if commit in undone:
                    continue
                if whole[commit] and commit not in meant:
                    warnings.append(f'{file} loses all {had} lines of {commit[:8]}')
                    blamed[commit] += 1
                else:
                    notes.append(f'{file} loses {gone} of {had} lines of {commit[:8]}')
    if not differ:
        print('No engine file changes.')
        return
    print()
    for note in notes:
        print(f'note     {note}')
    for warning in warnings:
        print(f'WARNING  {warning}')
    if not warnings:
        print(f'{differ} engine files differ. No earlier landing is undone.')
        return
    print(f'\n{"*" * 72}\n{len(warnings)} WARNINGS: this landing takes back work of\n')
    for commit, files in blamed.most_common():
        print(f'  {title(commit)}  ({files} file{"s" if files > 1 else ""})')
    print('\nIf you did not mean that, your engine tree lacks these landings: merge the\n'
          'base branch\'s engine tree into yours and write the patch again. If you did,\n'
          f'say so in the commit message and add {" ".join(f"--undoes {commit[:8]}" for commit in blamed)}\n{"*" * 72}')
    sys.exit(1)


if __name__ == '__main__':
    main()
