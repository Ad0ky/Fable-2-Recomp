#!/usr/bin/env python3
"""Port 2108 (rr6-nx): tools/key_defaults.py follows a name to what sets it, and only there:
  - a variable a function declares is that function's own, not another function's of the same name;
  - a value made in place, [] {..; return x;}(), is what it returns, also where a line it logs has the variable's name as a word;
  - a global is still found where a function sets it from a key.
  python tools/tests/key_defaults_names_test.py
"""
import os
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import key_defaults as kd  # noqa: E402

CODE = '''
REXCVAR_DEFINE_BOOL(first_key, true, "Renut", "a key that is on");
REXCVAR_DEFINE_BOOL(second_key, false, "Renut", "a key that is off");
bool FirstOn() {
  static const bool on = REXCVAR_GET(first_key);
  return on;
}
bool SecondOn() {
  static const bool on = [] {
    const bool key = REXCVAR_GET(second_key);
    if (key)
      Log("second_key: later on, not now");
    return key;
  }();
  return on;
}
void Draw(const Call &call) {
  if (on)
    return;
}
void Start() {
  g_wanted = REXCVAR_GET(first_key);
  wanted_too = REXCVAR_GET(first_key);
}
'''
failures = 0


def check(cond, what):
    global failures
    if not cond:
        failures += 1
        print('FAIL:', what)


with tempfile.TemporaryDirectory() as root:
    os.makedirs(os.path.join(root, 'app', 'src', 'renut_engine'))
    open(os.path.join(root, 'app', 'src', 'renut_engine', 'a.cpp'), 'w').write(CODE)
    open(os.path.join(root, 'app', 'some_switch_defaults.toml'), 'w').write('\n')
    kd.ROOT = root.replace('\\', '/')
    s = kd.Sources()
    draw = s.around(s.all.index('if (on)'))
    check(s.value('FirstOn()') is True, 'a key by its function')
    check(s.value('SecondOn()') is False and s.used == {'second_key'}, 'a value made in place, its name a word of a logged line')
    check(s.value('on', draw) is kd.UNKNOWN and s.missing, "another function's own variable")
    check(s.value('g_wanted', draw) is True, 'a global set from a key')
    check(s.value('wanted_too', draw) is True, 'one without g_, declared by no function')
    os.remove(os.path.join(root, 'app', 'some_switch_defaults.toml'))
    check(kd.Sources().keys == s.keys, "no settings file of the game (port 2119): the keys' own defaults")
print('key_defaults_names_test:', f'FAIL ({failures})' if failures else 'ok')
sys.exit(1 if failures else 0)
