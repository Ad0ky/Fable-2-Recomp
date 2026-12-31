"""Port 2310 (TD-nx's finding): a file handle kept open for the file's next open can read. The two conditions are cut out of the sources
(HostPathFile's destructor, FileHandle::OpenExisting for Windows and POSIX), compiled and run over every set of access rights."""
import os, re, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CXX = os.environ.get('CXX', 'clang++')


def read(*path):
    return open(os.path.join(ROOT, *path), encoding='utf-8').read().replace('\r\n', '\n')


def cut(text, start, end):
    a = text.index(start)
    return text[a:text.index(end, a)]


dtor = cut(read('sdk', 'src', 'filesystem', 'devices', 'host_path_file.cpp'), 'HostPathFile::~HostPathFile() {', '\n}\n')
rule = dtor[dtor.index('  const bool wants_write ='):dtor.index('{\n    static_cast<HostPathEntry*>(entry())->Park')]
win = cut(read('sdk', 'src', 'core', 'filesystem_win.cpp'), 'FileHandle::OpenExisting(', '\n}\n')
win = win[win.index('  DWORD open_access = 0;'):win.index('  DWORD share_mode')]
posix = cut(read('sdk', 'src', 'core', 'filesystem_posix.cpp'), 'FileHandle::OpenExisting(', '\n}\n')
rights = posix[posix.index('  constexpr uint32_t kReadRights'):posix.index('#if defined(__SWITCH__)')]
opens = posix[posix.index('  int open_access = O_RDONLY;'):posix.index('  // No O_APPEND')]
access = cut(read('sdk', 'include', 'rex', 'filesystem.h'), 'struct FileAccess {', '\n};') + '\n};\n'


def program(rule):
    return '''#include <cstdint>
#include <cstdio>
using DWORD = uint32_t;
enum : uint32_t { GENERIC_READ = 0x80000000u, GENERIC_WRITE = 0x40000000u, GENERIC_EXECUTE = 0x20000000u,
                  FILE_READ_DATA = 1, FILE_WRITE_DATA = 2, FILE_APPEND_DATA = 4 };
enum { O_RDONLY, O_WRONLY, O_RDWR };
%s
static uint32_t WindowsGives(uint32_t desired_access) {
%s  return open_access;
}
static int PosixGives(uint32_t desired_access) {
%s%s  return open_access;
}
struct Entry { bool is_read_only() const { return true; } };
static bool Parked(uint32_t access) {
  const auto file_access = [&] { return access; };
  static Entry the_entry;
  const auto entry = [&] { return &the_entry; };
  const bool file_handle_ = true;
%s return true;
  return false;
}
int main() {
  int wrong = 0, kept = 0, asked = 0;
  const uint32_t bits[] = {0x80000000u, 0x40000000u, 0x20000000u, 0x10000000u, 0x02000000u, 0x00100000u, 1, 2, 4, 8, 0x80, 0x100};
  for (uint32_t set = 0; set < 1u << 12; ++set) {
    uint32_t a = 0;
    for (int i = 0; i < 12; ++i) if (set >> i & 1) a |= bits[i];
#if REX_PLATFORM_WIN32
    const bool reads = (WindowsGives(a) & (GENERIC_READ | FILE_READ_DATA)) != 0;
    const bool writes = (WindowsGives(a) & (GENERIC_WRITE | FILE_WRITE_DATA | FILE_APPEND_DATA)) != 0;
#else
    const bool reads = PosixGives(a) != O_WRONLY, writes = PosixGives(a) != O_RDONLY;
#endif
    const bool parked = Parked(a);
    if (parked && (!reads || writes)) ++wrong;
    if (!parked && reads && !writes) ++asked;  // a handle worth keeping, closed
    kept += parked;
  }
  std::printf("%%d %%d %%d\\n", wrong, asked, kept);
}
''' % (access, win, rights, opens, rule)


def run(rule, windows):
    with tempfile.TemporaryDirectory() as tmp:
        src, exe = os.path.join(tmp, 't.cpp'), os.path.join(tmp, 't.exe')
        open(src, 'w').write(program(rule))
        subprocess.run([CXX, '-std=c++20', '-O1', '-static', '-w', '-DREX_PLATFORM_WIN32=%d' % windows, src, '-o', exe], check=True)
        return tuple(int(x) for x in subprocess.run([exe], capture_output=True, text=True, check=True).stdout.split())


bad = 0
for windows, name in ((1, 'Windows'), (0, 'POSIX and the Switch')):
    wrong, closed, kept = run(rule, windows)
    ok = not wrong and not closed and kept
    bad += not ok
    print('%s  %s: %d sets of rights keep their handle, %d of them cannot read or can write, %d readable ones closed'
          % ('ok  ' if ok else 'FAIL', name, kept, wrong, closed))
for what, broken in (('as before', rule.replace(' && can_read', '')), ('one right forgotten', rule.replace('FileAccess::kGenericRead | FileAccess::kFileReadData', 'FileAccess::kGenericRead')),
                     ('writers kept', rule.replace(' && !wants_write', ''))):
    assert broken != rule, what
    wrong, closed, kept = run(broken, 1)
    if not wrong and not closed: bad += 1; print('FAIL  planted mistake not found:', what)
print('parked_handle_reads_test: ' + ('%d FAILED' % bad if bad else 'all hold, 3 planted mistakes found'))
sys.exit(1 if bad else 0)
