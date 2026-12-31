"""Ports 2232 and 2233. The real KernelState::FindLoadedModule (cut out of sdk/src/system/kernel_state.cpp) on the PC with pretend
modules: a loaded DLL is found by its whole path, its bare name, and by its file name under another folder; the executable only by the
first two. Then the answer of XamXStudioRequest, a failure HRESULT, in the source. Mistakes are planted and must be found.
Needs a host C++ compiler (CXX, or clang++/g++); skipped without.
"""
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
TEST = r'''
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include "rex/system/module_name_rule.h"
static bool g_same = true;
namespace rex { namespace string {
inline bool utf8_equal_case(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) if (std::tolower((unsigned char)a[i]) != std::tolower((unsigned char)b[i])) return false;
  return true;
}
inline std::string_view utf8_find_name_from_guest_path(std::string_view p) { return rex::system::ModuleFileName(p); }
} }
namespace rex::system {
struct XModule {
  std::string path_, name_; bool exe = false;
  std::string_view path() const { return path_; }
  std::string_view name() const { return name_; }
  bool is_executable() const { return exe; }
  bool Matches(std::string_view n) const {
    return string::utf8_equal_case(string::utf8_find_name_from_guest_path(path()), n) || string::utf8_equal_case(name(), n) || string::utf8_equal_case(path(), n);
  }
};
template <class T> using object_ref = std::shared_ptr<T>;
struct Region { int Acquire() { return 0; } };
struct KernelState {
  std::vector<std::shared_ptr<XModule>> kernel_modules_, user_modules_;
  std::shared_ptr<XModule> exe;
  Region global_critical_region_;
  static std::shared_ptr<XModule> retain_object(XModule* m) { return {m, [](XModule*) {}}; }
  std::shared_ptr<XModule> GetExecutableModule() { return exe; }
  object_ref<XModule> FindLoadedModule(const std::string_view name, const std::string_view path, bool user_only = false);
};
static bool SameNameModules() { return g_same; }
#include "find_cut.inc"
}
int main() {
  using namespace rex::system;
  int bad = 0;
  #define CHECK(c) ((c) ? (void)0 : (void)(++bad, std::printf("FAIL line %d: %s\n", __LINE__, #c)))
  KernelState k;
  const std::string dev = R"(\Device\Harddisk0\Partition1\)";
  auto exe = std::make_shared<XModule>(XModule{dev + "default.xex", "default", true});
  auto a = std::make_shared<XModule>(XModule{dev + R"(media\SpeechFacade.xex)", "SpeechFacade"});
  auto b = std::make_shared<XModule>(XModule{dev + R"(media\XMediaFacade.xex)", "XMediaFacade"});
  auto c = std::make_shared<XModule>(XModule{R"(game:\zones\SpeechFacade.xex)", "SpeechFacade"});
  k.exe = exe;
  k.kernel_modules_ = {std::make_shared<XModule>(XModule{"xam.xex", "xam.xex"})};
  k.user_modules_ = {exe, a, b};
  auto find = [&](std::string n, bool user_only = false) { return k.FindLoadedModule(n, n, user_only).get(); };
  for (int same = 1; same >= 0; --same) {
    g_same = same;
    CHECK(find("") == exe.get());
    CHECK(find("kernel32.dll") == nullptr);
    CHECK(find("xam.xex") == k.kernel_modules_[0].get() && find("xam.xex", true) == nullptr);
    CHECK(find("XMediaFacade.xex") == b.get() && find("speechfacade.XEX") == a.get() && find("speechfacade") == a.get());
    CHECK(find(dev + R"(MEDIA\xmediafacade.xex)") == b.get());
    CHECK(find("default.xex") == exe.get());
    CHECK(find(R"(game:\other\default.xex)") == nullptr);                          // never the executable by its name alone
    CHECK(find(R"(game:\other\Speech.xex)") == nullptr && find(R"(game:\media\)") == nullptr);
    CHECK(find(R"(game:\other\XMediaFacade.xex)") == (same ? b.get() : nullptr));   // the port
    CHECK(find(R"(game:/other/xmediafacade.xex)") == (same ? b.get() : nullptr));
  }
  // The whole path first: two DLLs of one name (loaded with the key off, or before it).
  g_same = true;
  k.user_modules_ = {exe, a, b, c};
  CHECK(find(R"(game:\zones\SpeechFacade.xex)") == c.get() && find(dev + R"(media\SpeechFacade.xex)") == a.get());
  if (!bad) std::puts("find_loaded_module_test: ok");
  return bad ? 1 : 0;
}
'''
PLANTED = [
    ('!user_module->is_executable() && ', ''),
    ('if (SameNameModules()) {', 'if (true) {'),
    ('rex::system::SameModuleFile(user_module->path(), path)', 'rex::system::SameModuleFile(user_module->name(), path)'),
    ('if (user_module->Matches(path)) {', 'if (user_module->Matches(rex::system::ModuleFileName(path))) {'),
]


def xstudio_ok(text):
    m = re.search(r'^REX_EXPORT_STUB_RETURN_IF\(__imp__XamXStudioRequest, REXCVAR_GET\(xam_offline_answers\), (0x[0-9A-Fa-f]+)u\);', text, re.M)
    return bool(m) and int(m.group(1), 16) >= 0x80000000 and 'REX_EXPORT_STUB(__imp__XamXStudioRequest)' not in text


def main():
    misc = (ROOT / 'sdk/src/kernel/xam/xam_misc.cpp').read_text('utf-8')
    assert xstudio_ok(misc) and not xstudio_ok(misc.replace('0x80070057u', '0x00000001u'))
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++') or \
        next((p for p in (r'C:\devkitPro\msys2\clang64\bin\clang++.exe', r'C:\Program Files\LLVM\bin\clang++.exe') if os.path.exists(p)), None)
    if not cxx:
        print('SKIP: no host C++ compiler')
        return 0
    src = (ROOT / 'sdk/src/system/kernel_state.cpp').read_text('utf-8').replace('\r\n', '\n')
    load = src[src.index('KernelState::LoadUserModule('):]
    assert 'if (SameNameModules()) {' in load[:3000]  # port 547's own place, one key for both
    at = src.index('object_ref<XModule> KernelState::FindLoadedModule(')
    func = src[at:src.index('\n}\n', at) + 3]

    def run(func):
        with tempfile.TemporaryDirectory() as t:
            t = pathlib.Path(t)
            (t / 'find_cut.inc').write_text(func, 'utf-8')
            (t / 'test.cpp').write_text(TEST, 'utf-8')
            exe = t / 'test.exe'
            subprocess.run([cxx, '-std=c++20', '-O1', '-w', f'-I{t}', f'-I{ROOT / "sdk/include"}',
                            *(['-static'] if os.name == 'nt' else []), str(t / 'test.cpp'), '-o', str(exe)], check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)

    r = run(func)
    print(r.stdout.strip()[-800:])
    if r.returncode:
        return 1
    for right, wrong in PLANTED:
        assert func.count(right) == 1, right
        if run(func.replace(right, wrong)).returncode == 0:
            print('NOT FOUND, the planted mistake:', wrong or 'without ' + right)
            return 1
    print(f'{len(PLANTED) + 1} planted mistakes found')
    return 0


if __name__ == '__main__':
    sys.exit(main())
