#!/usr/bin/env python3
"""Port 2164: the log's start names the settings file's keys that nothing reads: those that stand behind a table ([input_p2]) although a setting has
their name, and those no setting of the build has. The real settings code (sdk/src/core/cvar.cpp) reads a file with both, with keys in their right
places, with a setting that comes later, and one without a fault.

    python tools/tests/unread_config_keys_test.py
"""
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
MAIN = r"""
#include <cstdio>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <rex/cvar.h>
namespace rex::cvar { std::string UnreadConfigKeys(bool misplaced); void LoadConfig(const std::filesystem::path&); }
namespace rex::platform::env { std::optional<std::string> get(std::string_view) { return std::nullopt; } }
REXCVAR_DEFINE_BOOL(check_a, false, "T", "");
REXCVAR_DEFINE_BOOL(check_b, false, "T", "");
REXCVAR_DEFINE_INT32(speed, 1, "T", "");
REXCVAR_DEFINE_INT32(input_p1_speed, 1, "T", "");  // (a table's own setting of the same last name)
REXCVAR_DEFINE_BOOL(input_p2_connected, false, "T", "");
int wrong = 0;
void Is(const char* what, const std::string& is, const std::string& be) {
  std::printf("%s %s: '%s'\n", is == be ? "ok   " : "WRONG", what, is.c_str());
  wrong += is != be;
}
void Load(const char* path, const char* text) { std::ofstream(path) << text; rex::cvar::testing::ResetAllForTesting(); rex::cvar::LoadConfig(path); }
int main(int, char** v) {
  Load(v[1], "check_a = true\nspeed = 5\n[input_p1]\nspeed = 7\n[input_p2]\nconnected = true\n");
  Is("a file without a fault, behind a table", rex::cvar::UnreadConfigKeys(true), "");
  Is("a file without a fault, unknown", rex::cvar::UnreadConfigKeys(false), "");
  Is("its values", std::to_string(REXCVAR_GET(check_a)) + std::to_string(REXCVAR_GET(speed)) + std::to_string(REXCVAR_GET(input_p1_speed)) + std::to_string(REXCVAR_GET(input_p2_connected)), "1571");
  Load(v[1], "old_key = 3\n[input_p2]\nconnected = true\ncheck_b = true\ncheck_a = true\nnobody = 1\n[log.levels]\ngpu = \"warn\"\n");
  Is("two keys at the end of the file", rex::cvar::UnreadConfigKeys(true), "check_a (behind [input_p2]), check_b (behind [input_p2])");
  Is("a key of no setting, at the top and in a table", rex::cvar::UnreadConfigKeys(false), "input_p2_nobody, old_key");
  Is("the two are not on", std::to_string(REXCVAR_GET(check_a)) + std::to_string(REXCVAR_GET(check_b)), "00");
  Load(v[1], "check_b = true\n");
  Is("a later file without them", rex::cvar::UnreadConfigKeys(true) + rex::cvar::UnreadConfigKeys(false), "");
  std::printf("%s\n", wrong ? "FAILED" : "ok");
  return wrong != 0;
}
"""
LOGGING = '#pragma once\n#include <string>\n' + ''.join('#define REXLOG_%s(...) ((void)0)\n' % x for x in ('DEBUG', 'INFO', 'WARN', 'ERROR'))


def main():
    app = (ROOT / 'sdk/src/ui/rex_app.cpp').read_text(encoding='utf-8')
    if app.count('UnreadConfigKeys(true)') != 1 or app.count('UnreadConfigKeys(false)') != 1 or app.index('UnreadConfigKeys(true)') < app.index('OnPostInitLogging();'):
        print('the start does not name them behind the log\'s opening')
        return 1
    env = dict(os.environ, PATH='C:/devkitPro/msys2/clang64/bin' + os.pathsep + os.environ['PATH'])
    third = ROOT / 'sdk/thirdparty'
    with tempfile.TemporaryDirectory() as d:
        t = pathlib.Path(d)
        (t / 'rex').mkdir()
        (t / 'rex/logging.h').write_text(LOGGING)
        (t / 't.cpp').write_text(MAIN, encoding='utf-8')
        r = subprocess.run([shutil.which('clang++', path=env['PATH']) or 'clang++', '-std=c++23', '-O0', '-static', '-fno-char8_t', '-I', str(t), '-I', str(ROOT / 'sdk/include'),
                            '-I', str(third / 'tomlplusplus/include'), '-I', str(third / 'cli11/include'), '-I', str(third / 'CLI11/include'), '-I', str(third / 'fmt/include'), '-DFMT_HEADER_ONLY', '-Wno-deprecated',
                            str(t / 't.cpp'), str(ROOT / 'sdk/src/core/cvar.cpp'), str(ROOT / 'sdk/src/core/cold_sort.cpp'), '-o', str(t / 't.exe')], env=env, capture_output=True, text=True)
        if r.returncode:
            print(r.stdout[-3000:] + r.stderr[-6000:])
            return 1
        r = subprocess.run([str(t / 't.exe'), str(t / 'player.toml')], env=env, capture_output=True, text=True, timeout=60)
        print((r.stdout + r.stderr).strip())
        return r.returncode


if __name__ == '__main__':
    sys.exit(main())
