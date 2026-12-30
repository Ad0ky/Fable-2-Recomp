#!/usr/bin/env python3
"""Port 2179 (naughty-bear-nx 4680d612, 2026-12-20): what D3D code without a hook writes while a frame is tiled lands in the ring sink. The
functions' own texts (RewindSegments, both KickOffs) from d3d/hooks/device.cpp, compiled with stand-ins, against a model of D3D's own writer
(room check, a word through the write pointer, sub_824DFEA0's way out when no segment can be had).
    python tools/tests/segment_sink_test.py
"""
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CXX = os.path.join(os.environ.get('LLVM_BIN', r'C:\devkitPro\msys2\clang64\bin'), 'clang++.exe')
D3D = os.path.join(ROOT, 'app/src/renut_engine/gpu/d3d')
device = open(os.path.join(D3D, 'hooks/device.cpp'), encoding='utf-8').read()
native = open(os.path.join(D3D, 'd3d_native.h'), encoding='utf-8').read()


def function(head):
    at = device.index(head)
    return device[at:device.index('\n}\n', at) + 3]


code = function('void RewindSegments(native::Device d) {') + function('u32 KickOff_hook(u32 device_va) {') + function('void KickOffSegment_hook(u32 device_va) {')
margin = re.search(r'constexpr u32 kRingSinkGuaranteeMargin = [^\n]*\n', device).group(0)
offset = re.search(r'constexpr u32 SegmentWrite = (0x[0-9A-F]+);', native).group(1)
create = function('u32 Direct3D_CreateDevice')
bad = 0


def check(ok, what):
    global bad
    print('%s  %s' % ('ok  ' if ok else 'FAIL', what), flush=True)
    bad += not ok


check(create.count('RewindSegments(d);') == 1 and create.index('std::memset(GuestPtr<u8>(device_va), 0') < create.index('RewindSegments(d);'), 'CreateDevice sets the words, after it has cleared the block')
PROGRAM = r"""
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
using u8 = uint8_t; using u32 = uint32_t;
u8 memory[0x8000];
struct be_u32 { u32 v; operator u32() const { return __builtin_bswap32(v); } };
namespace d3d { struct Device { u8 b[0x30]; be_u32 m_pRing; }; }
template <class T> T *GuestPtr(u32 va) { return va ? reinterpret_cast<T *>(memory) : nullptr; }
bool g_key = true;
#define REXCVAR_GET(x) g_key
#define RGPU_INFO(...) ++g_said
int g_said = 0, g_rewinds = 0, g_kicks = 0;
@MARGIN@
u32 g_ring_sink = 0;
u32 RingSinkSize() { return 4u << 20; }
bool g_recording = false;
bool IsRecordingCommandBuffer(u32) { return g_recording; }
void RunReadyCallbacks() {}
int g_sets = 0;
namespace native {
namespace off { constexpr u32 SegmentWrite = @OFFSET@; }
struct Device {
  u8 *bytes;
  explicit operator bool() const { return bytes; }
  u32 W(u32 at) const { return *reinterpret_cast<const be_u32 *>(bytes + at); }
  void SetW(u32 at, u32 v) const { ++g_sets; v = __builtin_bswap32(v); std::memcpy(bytes + at, &v, 4); }
};
Device DeviceOf(u32 va) { return {va ? memory : nullptr}; }
void RewindRing(Device) { ++g_rewinds; }
}  // namespace native
native::Device KickDevice(d3d::Device *, u32 va) { ++g_kicks; return native::DeviceOf(va); }
@CODE@
int bad = 0;
void Check(bool ok, const char *what) { std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
u32 g_low = ~0u, g_high = 0;
void Write(u32 words) {  // D3D's: "lwz r11,8(r3); lwz r10,12(r3); addi r9,r11,4; cmplw r9,r10; ble; bl grow", the store, the pointer kept
  const auto d = native::DeviceOf(1);
  for (u32 i = 0; i < words; ++i) {
    u32 at = d.W(native::off::SegmentWrite);
    if (at + 4 > d.W(native::off::SegmentWrite + 4)) {  // no segment can be had: what Naughty Bear's logs show
      at = 8;
      d.SetW(native::off::SegmentWrite + 4, 0xFFFFFFFCu);
    }
    g_low = at < g_low ? at : g_low; g_high = at + 4 > g_high ? at + 4 : g_high;
    d.SetW(native::off::SegmentWrite, at + 4);
  }
}
int main(int argc, char **) {
  g_key = argc == 1;
  const auto d = native::DeviceOf(1);
  RewindSegments(d); Check(!d.W(native::off::SegmentWrite) && !g_sets, "no ring sink yet: nothing");
  g_ring_sink = 0xA0000000u;
  RewindSegments(d);
  for (u32 frame = 0; frame < 5000; ++frame) { Write(160); (frame & 1) ? KickOffSegment_hook(1) : void(KickOff_hook(1)); g_recording = frame % 7 == 0; }
  if (!g_key) {
    Check(g_low == 8 && g_high > (2u << 20), "the key off: from guest address 8 upward, past the 2 MB the console has there");
    return bad != 0;
  }
  Check(g_low == g_ring_sink && g_high == g_ring_sink + 640, "5000 frames of 640 bytes, from both KickOffs and while recording: always the sink's first bytes");
  Check(g_said == 1, "the use of it said once");
  Write(((4u << 20) - kRingSinkGuaranteeMargin) / 4);
  Check(g_high == g_ring_sink + (4u << 20) - kRingSinkGuaranteeMargin && g_low == g_ring_sink, "a frame that fills it stays inside, short of the margin");
  KickOff_hook(1); g_sets = 0;
  for (int i = 0; i < 100; ++i) KickOff_hook(1);
  Check(!g_sets && g_kicks > 100 && g_rewinds > 100, "a game that writes none: no store at all, the KickOffs as before");
  RewindSegments(native::Device{nullptr}); KickOffSegment_hook(0); Check(KickOff_hook(0) == 0, "no device: nothing");
  return bad != 0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    src, exe = os.path.join(tmp, 't.cpp'), os.path.join(tmp, 't.exe')
    open(src, 'w', encoding='utf-8').write(PROGRAM.replace('@OFFSET@', offset).replace('@MARGIN@', margin).replace('@CODE@', code))
    subprocess.run([CXX, '-std=c++20', '-O1', src, '-o', exe, '-static'], check=True)
    bad += subprocess.run([exe]).returncode != 0
    print('--- renut_segment_sink = false', flush=True)
    bad += subprocess.run([exe, 'off']).returncode != 0
sys.exit(1 if bad else 0)
