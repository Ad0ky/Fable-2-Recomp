"""tools/ult_port_sync.py --range takes every commit (2026-12-18): before, only subjects matching "Port N" were taken, so the base's
multi-port commits ("Ports 908 and 909", "Ports 945-947") and its fixes without a number were silently left out of a sync.

A throwaway git repository with commits of each kind; ports_in_range must give all of them, oldest first, numbered, and --skip
must leave out only the numbers named.
Run: python tools/tests/ult_port_sync_range_test.py
"""
import os
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
import ult_port_sync as u  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

SUBJECTS = ['Port 900: a', 'Ports 908 and 909: b', 'Port 906 fix: c', 'Ports 945-947: d', 'Prompts: e', "Port 907's figures"]


def git(repo, *a):
    env = dict(os.environ, GIT_AUTHOR_NAME='t', GIT_AUTHOR_EMAIL='t@example.invalid', GIT_COMMITTER_NAME='t',
               GIT_COMMITTER_EMAIL='t@example.invalid')
    return subprocess.run(['git', '-C', repo, *a], capture_output=True, text=True, env=env, check=True).stdout.strip()


class TestRange(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        r = self.repo = self.tmp.name
        git(r, 'init', '-q')
        open(os.path.join(r, 'f.txt'), 'w').write('0\n')
        git(r, 'add', 'f.txt')
        git(r, 'commit', '-q', '-m', 'start')
        self.start = git(r, 'rev-parse', 'HEAD')
        for i, subject in enumerate(SUBJECTS):
            open(os.path.join(r, 'f.txt'), 'w').write('%d\n' % (i + 1))
            git(r, 'commit', '-q', '-am', subject)

    def tearDown(self):
        self.tmp.cleanup()

    def test_numbers(self):
        self.assertEqual([u.port_number(s) for s in SUBJECTS], [900, 908, 906, 945, 0, 907])

    def test_every_commit_taken(self):
        got = u.ports_in_range(self.repo, '%s..HEAD' % self.start, set())
        self.assertEqual([n for n, _ in got], [900, 908, 906, 945, 0, 907])  # oldest first, none left out

    def test_skip_only_the_named(self):
        got = u.ports_in_range(self.repo, '%s..HEAD' % self.start, {908, 945})
        self.assertEqual([n for n, _ in got], [900, 906, 0, 907])  # an unnumbered commit is never skipped

    def test_a_commit_by_either_git(self):
        """port 2114 (sa2-nx): devkitPro's git loses the braces of `rev^{commit}` when a Windows program starts it: "is no commit" for every one"""
        gits = ['git'] + [p for p in ('C:/devkitPro/msys2/usr/bin/git.exe', 'C:/Program Files/Git/cmd/git.exe') if os.path.isfile(p)]
        real = subprocess.run
        for exe in gits:
            seen = []

            def run(cmd, **kw):
                seen.append(cmd)
                return real([exe] + cmd[1:], **kw)
            u.subprocess.run = run
            try:
                self.assertTrue(u.is_commit(self.repo.replace(os.sep, '/'), self.start), exe)
                self.assertTrue(u.is_commit(self.repo.replace(os.sep, '/'), self.start[:9]), exe)
                self.assertFalse(u.is_commit(self.repo.replace(os.sep, '/'), 'nosuch'), exe)
                self.assertFalse(u.is_commit(self.repo.replace(os.sep, '/'), 'HEAD:f.txt'), exe)
            finally:
                u.subprocess.run = real
            self.assertFalse([c for c in seen if any(ch in ''.join(c[3:]) for ch in '{}*?')], 'nothing such a git takes for a pattern')

    def test_katamaris_own_files_stay_behind(self):
        """port 2114 (sa2-nx): files that hook the game at Katamari's addresses; the shared code behind Katamari's name is taken"""
        own = [os.path.join('app/src/cpu', f).replace(os.sep, '/') for f in os.listdir(os.path.join(ROOT, 'app', 'src', 'cpu')) if f.startswith('katamari_')]
        for f in own + ['app/src/cpu/katamari_wmv_ffmpeg.cpp']:
            self.assertTrue(f.startswith(u.SKIP_PREFIX) and f not in u.TAKEN, f)
        self.assertTrue('app/src/katamari_keys.cpp' in u.TAKEN)


if __name__ == '__main__':
    unittest.main()
