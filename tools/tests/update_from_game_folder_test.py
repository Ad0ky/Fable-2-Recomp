"""Port 2632: UPDATE: without an update folder, on real folders. The piece of Runtime::SetupVfs (sdk/src/system/runtime.cpp) that mounts it, as it
stands there, with the real file system (mods_folder_test.py's small stand-ins for settings, log and codecs): the game's folder with the update's
files in it, without them, with an update folder besides, with one that is not there, and the key off. Then planted mistakes, to be seen.

  python tools/tests/update_from_game_folder_test.py
"""
import os, pathlib, shutil, subprocess, sys, tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import mods_folder_test as base

ROOT = base.ROOT
MAIN = r"""
#include <rex/filesystem/device_path_rule.h>
#include <rex/filesystem/no_throw.h>
REXCVAR_DEFINE_BOOL(update_from_game_folder, true, "", "");
#define REXSYS_DEBUG(...) ((void)0)
#define REXSYS_INFO(...) TestLog('I', fmt::format(__VA_ARGS__))
@MOUNT@
static void Setup(VirtualFileSystem* file_system_, const fs::path& game, const fs::path& update_data_root_) {
  struct NoMods { rex::filesystem::mods::ModSet* get() const { return nullptr; } } mods;
  auto mount_path = "\\Device\\Harddisk0\\Partition1";
  if (MountHostFolder(*file_system_, mount_path, game, true, mods.get(), false)) std::printf("the game's folder was not mounted\n");
  file_system_->RegisterSymbolicLink("game:", mount_path);
  file_system_->RegisterSymbolicLink("d:", mount_path);
@PIECE@
}
static int g_bad = 0;
static void Check(bool ok, const char* what) { if (!ok) ++g_bad, std::printf("  FAILED %s\n", what); }
static void Put(const fs::path& p, const char* text) { fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << text; }
static std::string At(VirtualFileSystem& v, const char* path) {
  auto* e = v.ResolvePath(path);
  return e ? Text(static_cast<HostPathEntry*>(e)->host_path()) : "nothing";
}
int main(int, char** argv) {
  const fs::path at = argv[1];
  Put(at / "disc/default.xex", "disc's"); Put(at / "disc/data/list.bin", "disc list");
  Put(at / "both/default.xex", "disc's"); Put(at / "both/Default.XEXP", "patch"); Put(at / "both/data/list_patch.bin", "patch list"); Put(at / "both/data/list.bin", "disc list");
  Put(at / "update/default.xexp", "patch 2"); Put(at / "update/data/list_patch.bin", "patch list 2");
  std::string to;
  { VirtualFileSystem v; Setup(&v, at / "both", {});
    Check(At(v, "UPDATE:\\data\\list_patch.bin") == "patch list" && At(v, "update:/data/list_patch.bin") == "patch list", "the update's file in the game's folder is read through UPDATE:");
    Check(At(v, "game:\\data\\list_patch.bin") == "patch list" && At(v, "d:\\data\\list.bin") == "disc list", "the game's own names are as they were");
    Check(v.ResolvePath("UPDATE:\\") != nullptr, "the folder itself is there"); Check(At(v, "update:\\none.bin") == "nothing", "a file that is not there is not");
    Check(Logged("update: is that folder"), "said in the log"); }
  g_log.clear();
  { VirtualFileSystem v; Setup(&v, at / "disc", {});
    Check(!v.FindSymbolicLink("update:", to) && At(v, "update:\\data\\list.bin") == "nothing" && !Logged("that folder"), "a game without an update has no UPDATE:"); }
  { VirtualFileSystem v; Setup(&v, at / "both", at / "update");
    Check(At(v, "update:\\data\\list_patch.bin") == "patch list 2" && !Logged("that folder"), "an update folder goes first"); }
  { VirtualFileSystem v; Setup(&v, at / "both", at / "not there");
    Check(At(v, "update:\\data\\list_patch.bin") == "patch list", "an update folder that is not there"); }
  g_log.clear();
  FLAGS_update_from_game_folder = false;
  { VirtualFileSystem v; Setup(&v, at / "both", {});
    Check(!v.FindSymbolicLink("update:", to) && !Logged("that folder"), "the key off: as before");
    VirtualFileSystem w; Setup(&w, at / "both", at / "update"); Check(At(w, "update:\\data\\list_patch.bin") == "patch list 2", "the key off: an update folder as before"); }
  std::printf("%s\n", g_bad ? "BAD" : "GOOD");
  return g_bad != 0;
}
"""


def main():
    if os.name != 'nt':
        print('update_from_game_folder_test: skipped (its file system is filesystem_win.cpp)')
        return 0
    runtime = (ROOT / 'sdk/src/system/runtime.cpp').read_text(encoding='utf-8')
    mount = runtime[runtime.index('[[gnu::noinline]] static int MountHostFolder('):runtime.index('// Port 1950: null without a mods folder')]
    piece = runtime[runtime.index('  // Mount update_data_root as update:'):runtime.index('  if (mods) {\n    mods->Report();')]
    assert '// Port 2632' in piece and 'REXCVAR_DEFINE_BOOL(update_from_game_folder, true,' in runtime
    head = base.MAIN[:base.MAIN.index('int main(')].replace('../../sdk', (ROOT / 'sdk').as_posix())
    clang = shutil.which('clang++', path='C:/devkitPro/msys2/clang64/bin' + os.pathsep + os.environ['PATH'])
    if not clang:
        print('update_from_game_folder_test: skipped, no clang++')
        return 0
    env = dict(os.environ, PATH=os.path.dirname(clang) + os.pathsep + os.environ['PATH'])
    bad = 0
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        (t / 'stub/rex').mkdir(parents=True)
        (t / 'stub/rex/cvar.h').write_text(base.CVAR)
        (t / 'stub/rex/logging.h').write_text(base.LOGGING)
        third = ROOT / 'sdk/thirdparty'
        flags = ['-std=c++23', '-O1', '-fno-char8_t', '-DFMT_HEADER_ONLY', '-I', str(t / 'stub'), '-I', str(ROOT / 'sdk/include'), '-I', str(third / 'fmt/include'),
                 '-I', str(third / 'utfcpp/source'), '-I', str(third / 'simde')]
        objects = []
        for unit in base.UNITS:  # (once for all the programs below)
            objects.append(str(t / (unit.replace('/', '_') + '.o')))
            r = subprocess.run([clang] + flags + ['-c', str(ROOT / 'sdk/src' / unit), '-o', objects[-1]], env=env, capture_output=True, text=True)
            if r.returncode:
                print(r.stderr[-3000:])
                return 1

        def run(n, text):
            (t / 'main.cpp').write_text(head + MAIN.replace('@MOUNT@', mount).replace('@PIECE@', text), encoding='utf-8')
            exe, folder = str(t / ('t%d.exe' % n)), t / ('run%d' % n)
            folder.mkdir()
            r = subprocess.run([clang, '-static'] + flags + [str(t / 'main.cpp')] + objects + ['-o', exe, '-lshell32', '-lole32', '-luuid', '-lsynchronization'],
                               env=env, capture_output=True, text=True)
            if r.returncode:
                return 'NOT COMPILED ' + r.stderr[-1500:]
            return subprocess.run([exe, str(folder)], env=env, capture_output=True, text=True).stdout.strip()

        said = run(0, piece)
        bad += not said.endswith('GOOD')
        print("UPDATE: as Runtime::SetupVfs makes it: " + said)
        for n, (what, a, b) in enumerate((('for every game', ' &&\n      file_system_->ResolvePath("game:\\\\default.xexp")', ''),
                                          ("in front of the update's own folder", '!file_system_->FindSymbolicLink("update:", update_target)', 'true'),
                                          ('the key not asked', 'REXCVAR_GET(update_from_game_folder) && ', ''),
                                          ('only with no folder named', '!file_system_->FindSymbolicLink("update:", update_target)', 'update_data_root_.empty()'))):
            assert piece.count(a) == 1, what
            said = run(n + 1, piece.replace(a, b))
            seen = said.endswith('BAD')
            bad += not seen
            print(('seen: ' if seen else 'NOT SEEN: ') + 'planted, ' + what + ('' if seen else ': ' + said))
    print('update_from_game_folder_test: ' + ('%d FAILED' % bad if bad else 'all hold'))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
