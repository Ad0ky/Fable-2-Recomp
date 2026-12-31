#!/usr/bin/env python3
"""Ports 2478 and 2479 (saintsrow-nx, 2026-12-20): D3DDevice_GpuLoadShaderConstantF4's constants (d3d/hooks/state.cpp) and a recorded
command buffer that has room whatever the game's packet pool says (d3d/hooks/device.cpp). The functions' own texts, compiled
with stand-ins for the guest memory and the device.
    python tools/tests/recorded_buffer_room_test.py
"""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CXX = os.path.join(os.environ.get('LLVM_BIN', r'C:\devkitPro\msys2\clang64\bin'), 'clang++.exe')
D3D = os.path.join(ROOT, 'app/src/renut_engine/gpu/d3d')
device = open(os.path.join(D3D, 'hooks/device.cpp'), encoding='utf-8').read()
state = open(os.path.join(D3D, 'hooks/state.cpp'), encoding='utf-8').read()


def function(text, head):
    at = text.index(head)
    return text[at:text.index('\n}\n', at) + 3]


code = {
    'LOAD': function(state, 'static bool LoadShaderConstants(') + function(state, 'void GpuLoadShaderConstantF4Pointer(') +
    function(state, 'void GpuLoadShaderConstantF4('),
    'ROOM': function(device, 'bool RecordedBufferRoomOn()') + function(device, '[[maybe_unused]] bool RecordedBufferSpace('),
    'END': function(device, 'u32 D3DDevice_EndCommandBuffer_hook('),
}
PROGRAM = r"""
#include "renut_engine/gpu/d3d/gpu_constants_rule.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <type_traits>
using u8 = uint8_t; using u32 = uint32_t; using u64 = uint64_t;
template <class T> struct Big {
  T v;
  static T Turn(T x) { if constexpr (sizeof(T) == 8) return T(__builtin_bswap64(x)); else return T(__builtin_bswap32(x)); }
  operator T() const { return Turn(v); }
  Big &operator=(T x) { v = Turn(x); return *this; }
};
using be_u32 = Big<u32>; using be_u64 = Big<u64>;
alignas(16) u8 memory[0x20000];
constexpr u32 kDevice = 0x1000, kBuffer = 0x9000, kUnreadable = 0x18000;
template <class T> T *GuestPtr(u32 va) { return va ? reinterpret_cast<T *>(memory + va) : nullptr; }
bool GuestRangeReadable(const u8 *p, size_t n) { return p + n <= memory + kUnreadable; }
bool g_key = true;
#define REXCVAR_GET(x) g_key
int g_said = 0;
#define RGPU_INFO(...) ++g_said
namespace rex { template <class S, class F> bool LatchedFlag(S &, F f) { return f(); } }
bool g_recording = false;
bool IsRecordingCommandBuffer(u32) { return g_recording; }
int g_flushed = 0, g_unset = 0;
void FlushDeferredVertices(u32) { ++g_flushed; }
void PlainDrawsWhileRecording(u32, bool) { g_recording = false; }
namespace renut::gpu::d3d {
struct Constants { float VertexShaderF[256][4], PixelShaderF[256][4]; };
struct Device { be_u64 m_Pending[5]; Constants m_Constants; };
}
namespace d3d = renut::gpu::d3d;
@LOAD@
@ROOM@
namespace native {
namespace off { constexpr u32 CommandBuffer = 0x40, Flags1 = 0x44, Ring = 0x48, RingLimit = 0x4C; }
struct Device {
  u8 *bytes;
  explicit operator bool() const { return bytes; }
  u32 W(u32 at) const { return *reinterpret_cast<const be_u32 *>(bytes + at); }
  void SetW(u32 at, u32 v) const { *reinterpret_cast<be_u32 *>(bytes + at) = v; }
  u8 B(u32 at) const { return bytes[at]; }
  void SetB(u32 at, u8 v) const { bytes[at] = v; }
  void TouchTags() const {}
  void SetPending(u32, u64) const {}
};
Device DeviceOf(u32 va) { return {GuestPtr<u8>(va)}; }
void UnsetAll(Device) { ++g_unset; }
void RewindRing(Device) {}
u32 GpuAddress(u32 va) { return va | 0x40000000u; }
u32 Insert(u32 word, u32 v, u32 shift, u32 bits) { const u32 m = ((1u << bits) - 1) << shift; return (word & ~m) | ((v << shift) & m); }
}  // namespace native
constexpr u32 kBufferFlags = 0x6C, kE_OUTOFMEMORY = 0x8007000Eu;
@END@
int bad = 0;
void Check(bool ok, const char *what) { std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
u32 End(bool ran_out, bool recording) {
  const auto d = native::DeviceOf(kDevice);
  d.SetB(native::off::Flags1, ran_out ? 0x21 : 0x01);
  d.SetW(native::off::CommandBuffer, kBuffer);
  *GuestPtr<be_u32>(kBuffer + kBufferFlags) = 0xAB2u;
  g_recording = recording;
  return D3DDevice_EndCommandBuffer_hook(kDevice);
}
u32 BufferFlags() { return *GuestPtr<be_u32>(kBuffer + kBufferFlags); }
int main() {
  // The constants.
  auto *device = GuestPtr<d3d::Device>(kDevice);
  auto clear = [&] { std::memset(memory + kDevice, 0, sizeof(d3d::Device)); };
  for (u32 i = 0; i < 0x4000; ++i) memory[0x10000 + i] = u8(i * 7 + (i >> 8) + 1);
  const auto *vs = &device->m_Constants.VertexShaderF[0][0], *ps = &device->m_Constants.PixelShaderF[0][0];
  const auto only = [&](const float *stage, const float *other, u32 start, u32 count, u32 data) {
    static const u8 zero[4096] = {};
    const u8 *a = reinterpret_cast<const u8 *>(stage);
    return !std::memcmp(a + start * 16, memory + data, count * 16) && !std::memcmp(a, zero, start * 16) &&
           !std::memcmp(a + (start + count) * 16, zero, (256 - start - count) * 16) && !std::memcmp(other, zero, 4096);
  };
  clear();
  GpuLoadShaderConstantF4(kDevice, 0, 52, 0x10010, 192);
  Check(only(vs, ps, 52, 192, 0x10010) && u64(device->m_Pending[0]) == d3d::FloatConstantGroups(52, 192) && !u64(device->m_Pending[1]),
        "192 vertex constants from c52, those and no others");
  clear();
  device->m_Pending[1] = 5;
  GpuLoadShaderConstantF4(kDevice, 1, 3, 0x10000, 2);
  Check(only(ps, vs, 3, 2, 0x10000) && u64(device->m_Pending[1]) == (d3d::FloatConstantGroups(3, 2) | 5) && !u64(device->m_Pending[0]),
        "two pixel constants, beside what waited");
  clear();
  GpuLoadShaderConstantF4(kDevice, 0, 250, 0x10000, 0x10000);
  Check(only(vs, ps, 250, 6, 0x10000), "too many: the stage's end");
  clear();
  GpuLoadShaderConstantF4(kDevice, 0, 256, 0x10000, 1);
  GpuLoadShaderConstantF4(kDevice, 0, 0, 0x10000, 0);
  GpuLoadShaderConstantF4(kDevice, 0, 0, 0, 4);
  GpuLoadShaderConstantF4(kDevice, 0, 0, kUnreadable - 32, 4);
  GpuLoadShaderConstantF4(0, 0, 0, 0x10000, 4);
  static const u8 nothing[sizeof(d3d::Device)] = {};
  Check(!std::memcmp(memory + kDevice, nothing, sizeof nothing), "no such register, none, no data, unreadable data, no device: nothing");
  *GuestPtr<be_u32>(0x8000 + 24) = 0x10000;
  GpuLoadShaderConstantF4Pointer(kDevice, 0, 8, 4, 0x8000, 2);
  Check(only(vs, ps, 8, 4, 0x10020), "from a constant buffer (port 629), as before");
  clear();
  GpuLoadShaderConstantF4Pointer(kDevice, 1, 254, 300, 0x8000, 0);
  const u8 *after = memory + kDevice + sizeof(d3d::Device);
  Check(only(ps, vs, 254, 2, 0x10000) && !after[0] && !after[100], "from a constant buffer, too many: the stage's end");
  clear();
  GpuLoadShaderConstantF4Pointer(kDevice, 0, 9, 0, 0x8000, 0);
  GpuLoadShaderConstantF4Pointer(kDevice, 0, 8, 4, 0, 2);
  Check(!std::memcmp(memory + kDevice, nothing, sizeof nothing), "no constants, no constant buffer: nothing");

  // The room.
  auto *used = GuestPtr<be_u32>(0x9800), *room = GuestPtr<be_u32>(0x9804);
  *used = 77, *room = 78, g_recording = true;
  Check(RecordedBufferSpace(kDevice, 0x9800, 0x9804) && u32(*used) == 0 && u32(*room) >= 0x10000, "recording: nothing used, more than 64 KB free");
  Check(RecordedBufferSpace(kDevice, 0, 0), "no place for the answers: none written");
  *used = 77, *room = 78, g_recording = false;
  Check(!RecordedBufferSpace(kDevice, 0x9800, 0x9804) && u32(*used) == 77 && u32(*room) == 78, "not recording: the game's own function");
  g_recording = true, g_key = false;
  Check(!RecordedBufferSpace(kDevice, 0x9800, 0x9804) && u32(*room) == 78, "the key off: the game's own function");
  g_key = true;
  Check(!RecordedBufferSpace(0, 0x9800, 0x9804), "no device: the game's own function");

  // The end of a buffer.
  g_said = 0;
  Check(End(false, true) == 0 && BufferFlags() == 0xAB1u && !g_said, "a buffer that had room: done");
  Check(End(true, true) == 0 && BufferFlags() == 0xAB1u && g_said == 1, "the pool ran out: done all the same, and said");
  Check((native::DeviceOf(kDevice).B(native::off::Flags1) & 0x20) != 0, "the device writes nowhere until the next Begin, as before");
  Check(End(true, false) == kE_OUTOFMEMORY && BufferFlags() == 0xAB7u, "not recorded here: the pool's answer");
  g_key = false;
  Check(End(true, true) == kE_OUTOFMEMORY && BufferFlags() == 0xAB7u, "the key off: the pool's answer");
  Check(D3DDevice_EndCommandBuffer_hook(0) == 0, "no device: nothing");
  return bad != 0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    src, exe = os.path.join(tmp, 't.cpp'), os.path.join(tmp, 't.exe')
    for name, text in code.items():
        PROGRAM = PROGRAM.replace('@%s@' % name, text)
    open(src, 'w', encoding='utf-8').write(PROGRAM)
    subprocess.run([CXX, '-std=c++20', '-O1', '-I', os.path.join(ROOT, 'app/src'), src, '-o', exe, '-static'], check=True)
    sys.exit(subprocess.run([exe]).returncode)
