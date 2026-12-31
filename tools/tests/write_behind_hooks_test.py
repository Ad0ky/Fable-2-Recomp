"""Port 2592 (brazuca-nx, 2026-12-28): every place that reaches a file of a write-behind device by its path tells the queue first, and only
the utility partition is such a device: never a save's, a profile's or the game's own. Port 2593: a slow write is timed.
Run: python tools/tests/write_behind_hooks_test.py (exit 0: all pass)"""
import re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
bad = []


def check(ok, what):
    if not ok:
        bad.append(what)


def read(name):
    return (ROOT / name).read_text(encoding='utf-8').replace('\r\n', '\n')


def body(text, head):
    at = text.index(head)
    return text[at:text.index('\n}\n', at)]


def before(text, first, then, what):
    a, b = text.find(first), text.find(then)
    check(0 <= a < b, '%s: %r is not before %r' % (what, first, then))


entry = read('sdk/src/filesystem/devices/host_path_entry.cpp')
before(body(entry, 'X_STATUS HostPathEntry::Open('), 'RetireWriteBehind(host_path_, /*keep=*/true)', 'WrapWriteBehind(', 'Open')
before(body(entry, 'HostPathEntry::OpenMapped('), 'RetireWriteBehind(', 'MappedMemory::Open(', 'OpenMapped')
before(body(entry, 'bool HostPathEntry::Truncate('), 'DiscardWriteBehind(', 'TruncateOpenFile(', 'Truncate')
before(body(entry, 'bool HostPathEntry::DeleteEntryInternal('), 'RetireWriteBehind(full_path', 'RemoveTree(', 'Delete (a folder)')
before(body(entry, 'bool HostPathEntry::DeleteEntryInternal('), 'RetireWriteBehind(full_path', 'std::filesystem::remove(', 'Delete (a file)')
rename = body(entry, 'X_STATUS HostPathEntry::RenameEntryInternal(')
before(rename, 'RetireWriteBehind(host_path_, /*keep=*/true)', 'ReplaceByRename(', 'Rename')
before(rename, 'return X_STATUS_ACCESS_DENIED', 'RetireWriteBehind(new_host_path, /*keep=*/false)', 'Rename: a refused one drops nothing')
before(body(entry, 'void HostPathEntry::update('), 'WriteBehindKnows(', 'GetInfo(', 'update')
file = read('sdk/src/filesystem/devices/host_path_file.cpp')
before(body(file, 'X_STATUS HostPathFile::Rename('), 'RetireWriteBehind(', 'file_handle_.reset()', 'File::Rename')
before(body(file, 'X_STATUS HostPathFile::WriteSync('), 'deferred()', 'entry_->update()', 'WriteSync asks the card for the size')
check('KnownSize(length)' in body(file, 'X_STATUS HostPathFile::SetLength('), 'SetLength: the size')

users = []
for path in sorted((ROOT / 'sdk/src').rglob('*.cpp')) + sorted((ROOT / 'app/src').rglob('*.cpp')):
    if 'WritesFromMemory()' in (text := path.read_text(encoding='utf-8', errors='replace')):
        users.append((path.relative_to(ROOT).as_posix(), text.count('WritesFromMemory()')))
check(users == [('sdk/src/kernel/xboxkrnl/xboxkrnl_io.cpp', 1)], 'devices written from memory: %s' % users)
kernel = read('sdk/src/kernel/xboxkrnl/xboxkrnl_io.cpp')
check('WritesFromMemory()' in body(kernel, 'u32 StfsCreateDevice_entry('), 'the utility partition')
write = body(kernel, 'u32 NtWriteFile_entry(')
before(write, 'NowUs()', 'file->Write(', 'NtWriteFile')
before(write, 'file->Write(', 'NoteWrite(', 'NtWriteFile')
for name in ('sdk/src/system/runtime.cpp', 'sdk/src/ui/rex_app.cpp'):
    check(len(re.findall(r'FinishWriteBehind\(', read(name))) == 1, name + ': the last writes')
before(body(read('sdk/src/ui/rex_app.cpp'), 'void ReXApp::OnClosing('), 'FinishWriteBehind(', '__libnx_exit(0)', 'OnClosing')

print('\n'.join(bad) or 'the queue is told everywhere')
sys.exit(1 if bad else 0)
