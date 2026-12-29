"""tools/check-engine-landing.py: a landing that drops earlier work is reported, any other is not."""
import pathlib
import shutil
import subprocess
import sys
import tempfile
import unittest

TOOL = pathlib.Path(__file__).resolve().parents[1] / 'tools/check-engine-landing.py'
PATCH = 'engine/patches/0001-haiku-port.patch'


def part(name, *lines, at=1):
    hunk = ''.join(f'+{line}\n' for line in lines)
    return (f'diff --git a/{name} b/{name}\nindex {"1" * 40}..{at:040x} 100644\n--- a/{name}\n+++ b/{name}\n'
            f'@@ -{at},1 +{at},{len(lines) + 1} @@\n context {at}\n{hunk}')


FIRST = ['int first = 1;', 'int second = 2;', 'int third = 3;']
TOUCH = ['bool touches = true;', 'void touchBegan();', 'void touchEnded();']


class EngineLanding(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = pathlib.Path(folder.name)
        for name in ('tools', 'engine/patches', 'engine/windows'):
            (self.root / name).mkdir(parents=True)
        shutil.copy(TOOL, self.root / 'tools')
        self.git('init', '-q', '-b', 'main')
        self.land('first', part('a.cpp', *FIRST), part('b.cpp', *FIRST))
        self.touch = self.land('touch', part('a.cpp', *FIRST, *TOUCH), part('b.cpp', *FIRST), part('new.h', *TOUCH))

    def git(self, *arguments):
        return subprocess.run(['git', '-C', self.root, '-c', 'user.name=t', '-c', 'user.email=t@example.com', *arguments],
                              check=True, text=True, stdout=subprocess.PIPE).stdout.strip()

    def land(self, subject, *parts, patch=PATCH):
        (self.root / patch).write_text(''.join(parts))
        self.git('add', '-A')
        self.git('commit', '-q', '-m', subject)
        return self.git('rev-parse', 'HEAD')

    def check(self, *arguments):
        result = subprocess.run([sys.executable, self.root / 'tools/check-engine-landing.py', '--base', 'HEAD', *arguments],
                                text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        return result.returncode, result.stdout

    def test_a_patch_from_an_older_tree_is_reported(self):
        (self.root / PATCH).write_text(part('a.cpp', *FIRST) + part('b.cpp', *FIRST, 'int mine = 4;'))
        code, output = self.check()
        self.assertEqual(code, 1, output)
        self.assertIn('WARNING  a.cpp goes back', output)
        self.assertIn('WARNING  new.h goes back', output)
        self.assertNotIn('WARNING  b.cpp', output)
        self.assertEqual(self.check('--undoes', self.touch)[0], 0)

    def test_lost_lines_are_seen_beside_a_new_change(self):
        (self.root / PATCH).write_text(part('a.cpp', *FIRST, 'int mine = 4;') + part('b.cpp', *FIRST) + part('new.h', *TOUCH))
        code, output = self.check()
        self.assertEqual(code, 1, output)
        self.assertIn('WARNING  a.cpp loses all 3 lines', output)

    def test_ordinary_changes_pass(self):
        changed = [TOUCH[0], TOUCH[1], 'void touchEnded(bool cancelled);']
        (self.root / PATCH).write_text(part('a.cpp', *FIRST, *changed, at=7) + part('b.cpp', *FIRST, at=9) + part('new.h', *TOUCH))
        code, output = self.check()
        self.assertEqual(code, 0, output)
        self.assertIn('note     a.cpp loses 1 of 3 lines', output)

    def test_windows_patches_count_too(self):
        name = 'engine/windows/touch.patch'
        self.land('windows first', part('w.cpp', *FIRST), patch=name)
        self.land('windows touch', part('w.cpp', *FIRST, *TOUCH), patch=name)
        (self.root / name).write_text(part('w.cpp', *FIRST))
        code, output = self.check()
        self.assertEqual(code, 1, output)
        self.assertIn('WARNING  w.cpp goes back', output)

    def test_a_checkout_that_is_behind_is_refused(self):
        self.git('branch', 'ahead')
        self.git('checkout', '-q', 'ahead')
        self.land('newer', part('a.cpp', *FIRST), part('b.cpp', *FIRST, *TOUCH))
        self.git('checkout', '-q', 'main')
        result = subprocess.run([sys.executable, self.root / 'tools/check-engine-landing.py', '--base', 'ahead'],
                                text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.assertEqual(result.returncode, 1)
        self.assertIn('is not on top of', result.stdout)


if __name__ == '__main__':
    unittest.main()
