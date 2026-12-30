#!/usr/bin/env python3
"""banjo_renut_recorders_plain (A/B 4258): the hooks' short way on a recording device against the general setters.

The hooks' own bodies (d3d/hooks/state.cpp and hooks/draw.cpp: RENUT_QUICK_HOOK_RECORDERS) and the general functions (d3d_native_state.cpp) are
taken out of the sources and run on two copies of a small guest memory, 26 to 39 render states, the sampler states, textures, vertex and index
buffers, declarations and shaders, with random arguments, in random order:
- the guest memory is the same byte for byte after every call (the device, the resources' headers);
- each chunk that changed is marked, and nothing is marked that the general way leaves unmarked (it may mark a chunk written back to what it was);
- the marks are the recording device's slot's, no other's; the drawing thread's lists (headers, code ahead) are not touched;
- a device without an entry in the map, a switch off, a fence in the device: the short way declines and has done nothing.

    python tools/tests/recorders_plain_test.py        (needs a host C++ compiler; skipped without)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = ROOT + '/app/src/renut_engine/gpu/'

GUEST = r'''#pragma once
#include <cstdint>
#include <rex/types.h>
namespace renut::gpu {
inline uint8_t *g_guest = nullptr;
template <typename T> inline T *GuestPtr(uint32_t va) { return va ? reinterpret_cast<T *>(g_guest + va) : nullptr; }
template <typename T> inline T *GuestPhysicalPtr(uint32_t va) { return GuestPtr<T>(va); }
}
'''

HEAD = r'''
#include <cstdio>
#include <cstring>
#include <functional>
#include <random>
#include <string>
#include <vector>
#include "renut_engine/gpu/d3d/d3d_native_setters.h"
#include "renut_engine/gpu/d3d/code_ahead.h"
using namespace renut::gpu;
using namespace renut::gpu::native;
bool renut::gpu::host_batch::CensusOn() { return false; }
decltype(renut::gpu::g_shader_look) renut::gpu::g_shader_look{};
decltype(renut::gpu::ask_ahead::g_asks) renut::gpu::ask_ahead::g_asks{};
namespace ssasr::host50 { constexpr int N(int i) { return i; } constexpr int H(int i) { return i; } inline bool On(int i) { return i != 61; } }
#define REXLOG_ERROR(...) (void)0
namespace renut::gpu::native {
u32 TouchSlotSlow(u32) { std::abort(); }
#define CodeStep(site) std::abort()  // (the drawing thread's list: no recording device's setter may get here)
SetterSwitches g_latches;
const SetterSwitches &SetterLatches() { return g_latches; }
void HeaderSeqNote(const Device &d, u32) { if (d.slot >= kTouchSlots) std::abort(); }
namespace setters {
static HeaderWords g_header_words;
constinit HeaderSeq g_header_seq(g_header_words);
void SetTextureLook(u64, u8 *, u32, u32) { std::abort(); }
void SetStreamSourceLook(u64, u8 *, u32, u32, u32, u32) { std::abort(); }
}
'''

MAIN = r'''
namespace banjo::renut_gpu {
template <auto F> struct QuickHook { static constexpr bool kHas = false; };
template <u32 State> void SetRenderStateHook(u32, u32) {}
template <u32 State> void SetSamplerStateHook(u32, u32, u32) {}
void D3DDevice_SetTexture_hook(u32) {}
void D3DDevice_SetStreamSource_hook(u32, u32) {}
void D3DDevice_SetIndices_hook(u32, u32, u32) {}
void D3DDevice_SetVertexDeclaration_hook(u32, u32, u32, u32) {}
void D3DDevice_SetVertexShader_hook(u32, u32, u32, u32, u32) {}
void D3DDevice_SetPixelShader_hook(u32, u32, u32, u32, u32, u32) {}
void D3DDevice_SetVertexShaderConstantB_hook(u32, u32, u32, u32, u32, u32, u32) {}
void D3DDevice_SetPixelShaderConstantB_hook(u32, u32, u32, u32, u32, u32, u32, u32) {}
namespace { namespace setters = ::renut::gpu::native::setters; }
'''

TAIL = r'''
}  // namespace banjo::renut_gpu
namespace {
using namespace banjo::renut_gpu;
constexpr u32 kGuest = 0x20000, kDevice = 0x4000, kResources = 0x10000, kResourceBytes = 64, kSlot = 5;
std::vector<u8> a(kGuest), b(kGuest);
std::mt19937 rng(11);
int bad = 0;
void Bad(const std::string &what) { if (++bad < 20) std::printf("WRONG %s\n", what.c_str()); }
u32 Resource() { return rng() % 9 ? kResources + (rng() % 40) * kResourceBytes : 0; }
u32 Value() {
  static const float f[] = {0.0f, -1.0f, 0.5f, 1.0f, 2.25f, -0.125f, 16.0f};
  switch (rng() % 4) {
    case 0: return rng() % 2;
    case 1: return rng() % 17;
    case 2: return std::bit_cast<u32>(f[rng() % 7]);
    default: return rng() % 256;
  }
}
struct Call { std::string name; PPCContext ctx; std::function<void()> general; std::function<bool()> quick; };
template <u32 S> Call State(u32 va) {
  Call c{"render state " + std::to_string(S), {}, {}, {}};
  c.ctx.r3.u32 = va; c.ctx.r4.u32 = Value();
  c.general = [x = c.ctx] { setters::kRenderStateFns<Device>[S](DeviceAt(x.r3.u32), x.r4.u32); };
  c.quick = [x = c.ctx]() mutable { return QuickHook<SetRenderStateHook<S>>::Run(x, g_guest); };
  return c;
}
template <u32 S> Call Sampler(u32 va) {
  Call c{"sampler state " + std::to_string(S), {}, {}, {}};
  c.ctx.r3.u32 = va; c.ctx.r4.u32 = rng() % 26; c.ctx.r5.u32 = S < 3 ? rng() % 8 : S == 4 || S == 5 ? (rng() % 4 == 3 ? 4 : rng() % 3) : Value();
  c.general = [x = c.ctx] { setters::kSamplerStateFns<Device>[S](DeviceAt(x.r3.u32), x.r4.u32, x.r5.u32); };
  c.quick = [x = c.ctx]() mutable { return QuickHook<SetSamplerStateHook<S>>::Run(x, g_guest); };
  return c;
}
template <auto Hook, class General> Call Other(const char *name, u32 va, u32 r4, u32 r5, u32 r6, u32 r7, General general) {
  Call c{name, {}, {}, {}};
  c.ctx.r3.u32 = va; c.ctx.r4.u32 = r4; c.ctx.r5.u32 = r5; c.ctx.r6.u32 = r6; c.ctx.r7.u32 = r7;
  c.general = [x = c.ctx, general] { general(DeviceAt(x.r3.u32), x); };
  c.quick = [x = c.ctx]() mutable { return QuickHook<Hook>::Run(x, g_guest); };
  return c;
}
using Make = Call (*)(u32);
const Make kMakes[] = {
    MAKES
    [](u32 va) { return Other<D3DDevice_SetTexture_hook>("SetTexture", va, rng() % 26, Resource(), 0, 0,
                   [](Device d, const PPCContext &x) { SetTexture(d, x.r4.u32, x.r5.u32); }); },
    [](u32 va) { return Other<D3DDevice_SetStreamSource_hook>("SetStreamSource", va, rng() % 16, Resource(), rng() % 8 * 4, rng() % 32 * 4,
                   [](Device d, const PPCContext &x) { SetStreamSource(d, x.r4.u32, x.r5.u32, x.r6.u32, x.r7.u32); }); },
    [](u32 va) { return Other<D3DDevice_SetIndices_hook>("SetIndices", va, Resource(), 0, 0, 0,
                   [](Device d, const PPCContext &x) { SetIndices(d, x.r4.u32); }); },
    [](u32 va) { return Other<D3DDevice_SetVertexDeclaration_hook>("SetVertexDeclaration", va, Resource(), 0, 0, 0,
                   [](Device d, const PPCContext &x) { SetVertexDeclaration(d, x.r4.u32); }); },
    [](u32 va) { return Other<D3DDevice_SetVertexShader_hook>("SetVertexShader", va, Resource(), 0, 0, 0,
                   [](Device d, const PPCContext &x) { SetVertexShader(d, x.r4.u32); }); },
    [](u32 va) { return Other<D3DDevice_SetPixelShader_hook>("SetPixelShader", va, Resource(), 0, 0, 0,
                   [](Device d, const PPCContext &x) { SetPixelShader(d, x.r4.u32); }); },
};
uint64_t Marks(uint64_t *others) {
  uint64_t mine = 0;
  *others = 0;
  for (u32 s = 0; s < kTouchSlots + kTouchSinks; ++s) {
    (s == kSlot ? mine : *others) |= TakeMarks(g_touch[s]);
  }
  return mine;
}
}  // namespace
int main() {
  for (u32 at = kDevice; at < kDevice + 0x4000; at += 4)
    if (rng() % 2) { const u32 v = __builtin_bswap32(Value()); std::memcpy(a.data() + at, &v, 4); }
  for (u32 at = kResources; at < kGuest; ++at)
    a[at] = u8(rng());
  std::memset(a.data() + kDevice + off::FenceTag, 0, 4);
  // (numbers in the places the viewport and the biases are worked out from; its surfaces: headers among the resources)
  for (u32 at : {off::RenderTargets, off::RenderTargets + 4, off::RenderTargets + 8, off::RenderTargets + 12, off::DepthStencil}) {
    const u32 v = __builtin_bswap32(Resource()); std::memcpy(a.data() + kDevice + at, &v, 4);
  }
  for (u32 at : {off::IndexBuffer}) { const u32 v = __builtin_bswap32(Resource()); std::memcpy(a.data() + kDevice + at, &v, 4); }
  for (u32 s = 0; s < 26; ++s) { const u32 v = __builtin_bswap32(Resource()); std::memcpy(a.data() + kDevice + off::Textures + 4 * s, &v, 4); }
  for (u32 s = 0; s < 16; ++s) { const u32 v = __builtin_bswap32(Resource()); std::memcpy(a.data() + kDevice + off::StreamSources + 4 * s, &v, 4); }
  b = a;
  g_setter_hot.on = g_setter_hot.fixed_states = g_setter_hot.fixed_samplers = true;
  g_touch_va[kSlot] = kDevice;
  g_touch_map[TouchMapIndex(kDevice)] = uint64_t(kDevice) << 32 | kSlot;
  uint64_t calls = 0, changed_calls = 0, declined = 0;
  std::vector<u8> before(kGuest);
  for (u32 i = 0; i < 600000; ++i) {
    const Call c = kMakes[rng() % std::size(kMakes)](kDevice);
    const u32 how = rng() % 64;
    if (how < 4) {  // declined, and nothing done
      g_guest = b.data();
      g_setter_hot.recorders_plain = how != 0;
      if (how == 1) g_touch_map[TouchMapIndex(kDevice)] = uint64_t(kDevice + 64) << 32 | kSlot;
      if (how == 2) g_touch_map[TouchMapIndex(kDevice)] = uint64_t(kDevice) << 32 | (kTouchSlots + 3);
      const bool fence = how == 3 && c.name.starts_with("Set") && (c.name == "SetTexture" || c.name == "SetStreamSource" || c.name == "SetIndices");
      if (fence) b[kDevice + off::FenceTag + 3] = 8;
      before = b;
      if (how != 3 || fence) {
        ++declined;
        uint64_t others;
        if (c.quick() || before != b || Marks(&others) || others) Bad(c.name + ": not declined");
      }
      b[kDevice + off::FenceTag + 3] = 0;
      g_touch_map[TouchMapIndex(kDevice)] = uint64_t(kDevice) << 32 | kSlot;
    }
    g_setter_hot.recorders_plain = true;
    before = a;
    uint64_t others_a, others_b;
    g_guest = a.data();
    c.general();
    const uint64_t marks_a = Marks(&others_a);
    g_guest = b.data();
    const bool done = c.quick();
    const uint64_t marks_b = Marks(&others_b);
    uint64_t changed = 0;
    for (u32 at = 0; at < 0x4000; at += 64)
      if (std::memcmp(before.data() + kDevice + at, a.data() + kDevice + at, 64))
        changed |= TouchBit(at);
    ++calls, changed_calls += changed != 0;
    if (!done) Bad(c.name + ": declined");
    if (a != b) { Bad(c.name + ": other bytes"); b = a; }
    if (changed & ~marks_b) Bad(c.name + ": a change without its mark");
    if (marks_b & ~marks_a) Bad(c.name + ": a mark the general way has not");
    if (others_a | others_b) Bad(c.name + ": another slot's marks");
  }
  std::printf("%llu calls, %llu of them changed the device, %llu declined, %d wrong\n", (unsigned long long)calls, (unsigned long long)changed_calls,
              (unsigned long long)declined, bad);
  return bad || changed_calls < calls / 20;
}
'''


def function(text, start):
    i = text.index('\n' + start) + 1
    return text[i:text.index('\n}\n', i) + 3]


def main():
    cxx = shutil.which('clang++')
    if not cxx:
        print('no host C++ compiler: skipped')
        return 0
    state = open(GPU + 'd3d/d3d_native_state.cpp', encoding='utf-8').read()
    hooks = open(GPU + 'd3d/hooks/state.cpp', encoding='utf-8').read()
    draw = open(GPU + 'd3d/hooks/draw.cpp', encoding='utf-8').read()
    memo = state[state.index('struct SsFilterMemo {'):]
    memo = memo[:memo.index('}  // namespace\n')]
    general = ''.join(function(state, s) for s in (
        'void StoreWord(', 'void StoreHalf(', 'void StoreByte(', 'void StoreQuad(', 'void StoreWords('))
    general += 'void DirtyPending(Device d, u32 word, u64 bits) { d.SetPending(word, d.Pending(word) | bits); }\n'
    general += 'void TagResourceFence(Device device, u32 resource, bool read_fence);\nnamespace setters {\n'
    general += function(state, 'void StoreBlendControl(') + function(state, 'void StoreBlendWords(') + memo + function(state, 'void SsFilter(') + '}\n'
    general += 'using namespace setters;\n' + function(state, 'static u64 PlainOf(')
    general += 'static u8 *BaseOf(const Device &d) { return d.bytes - d.va; }\n'
    general += ''.join(function(state, s) for s in (
        'void SetScissorRect(Device', 'void setters::SetScissorRect(', 'void SetViewport(Device', 'void setters::SetViewport(u64',
        'void TagResourceFence(', 'bool setters::RecordingSetTexture(', 'bool setters::RecordingSetStreamSource(',
        'bool setters::RecordingSetIndices(', 'void SetTexture(Device', 'void SetStreamSource(Device', 'void SetIndices(Device',
        'void SetVertexDeclaration(Device', 'void SetVertexShader(Device', 'void SetPixelShader(Device'))
    general = re.sub(r'  if \(::renut::gpu::host_batch::CensusOn\(\)\).*\n.*\n', '', general)
    bodies = hooks[hooks.index('#define RENUT_QUICK_STATE(state)'):hooks.index('RENUT_QUICK_HOOK(D3DDevice_SetPredication_hook')]
    shaders = draw[draw.index('RENUT_QUICK_HOOK_RECORDERS(D3DDevice_SetVertexShader_hook'):]
    shaders = shaders[:shaders.index('}  // namespace banjo::renut_gpu')]
    makes = ''.join('State<%s>, ' % s for s in re.findall(r'RENUT_QUICK_STATE\((\d+)\)', bodies))
    makes += ''.join('Sampler<%s>, ' % s for s in re.findall(r'RENUT_QUICK_SAMPLER\((\d+)\)', bodies))
    text = HEAD + general + '}\nnamespace renut::gpu { inline void AskLastBinding(u32) { std::abort(); } }\n' + MAIN + bodies + shaders + TAIL.replace('MAKES', makes)
    with tempfile.TemporaryDirectory(prefix='recorders_plain_') as d:
        os.makedirs(d + '/renut_engine/gpu/guest')
        open(d + '/renut_engine/gpu/guest/guest_memory.h', 'w').write(GUEST)
        open(d + '/main.cpp', 'w', encoding='utf-8').write(text)
        inc = [d, ROOT + '/app/src', ROOT + '/app/src/renut_engine/gpu/shaders', ROOT + '/app/thirdparty/plume', ROOT + '/sdk/include',
               ROOT + '/sdk/thirdparty/fmt/include', ROOT + '/sdk/thirdparty/spdlog/include', ROOT + '/sdk/thirdparty/simde',
               ROOT + '/sdk/thirdparty/tomlplusplus/include', ROOT + '/sdk/thirdparty/xxHash']
        exe = d + '/main.exe'
        cmd = [cxx, '-std=gnu++23', '-O1', '-static', '-w', '-DFMT_HEADER_ONLY=1', '-DSPDLOG_FMT_EXTERNAL=1']
        for i in inc:
            cmd += ['-I', i]
        if os.environ.get('KEEP'):
            shutil.copy(d + '/main.cpp', os.environ['KEEP'])
        if subprocess.run(cmd + [d + '/main.cpp', '-o', exe]).returncode:
            return 1
        done = subprocess.run([exe], capture_output=True, text=True)
        print(done.stdout.strip())
        return int(done.returncode != 0)


if __name__ == '__main__':
    failed = main()
    print('FAILED' if failed else 'OK')
    sys.exit(1 if failed else 0)
