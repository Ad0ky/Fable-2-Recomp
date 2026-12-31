#!/usr/bin/env python3
"""Port 2242 (2026-12-30): the numbers games rely on, through every float form of the Switch build that is on by default.

Port 2044's one step made 0.9999943 of vrsqrtefp(1.0): "16 bits, more than the console's 12" was true, and a game's logos and menus were gone. Here
the special numbers have to come out right, whatever the error elsewhere: powers of two and four, whole numbers and their reciprocals, squares, a
unit vector's length behind no, one and two of a game's own rounds, whole exponents, an identity and an orthographic matrix times a position (z = 0
and w = 1 stay), a * b - c of equal numbers, a number and its negation, 0, -0 and infinity.

    python tools/tests/special_numbers_test.py [--work DIR]

The forms are the texts the post-codegen steps write, with the defines app/CMakeLists.txt's defaults give, compiled by the Switch's own compiler; its
machine code is translated for the PC (a64_on_pc.py) and run in the flush mode, beside the PC build's forms. Then planted faults, port 2044's one step
the first: each has to be found, and by its own group. Needs devkitA64, clang++ with AVX2 and Windows; without them only the options are looked at."""
import concurrent.futures
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__)).replace('\\', '/')
ROOT = os.path.abspath(os.path.join(HERE, '..', '..')).replace('\\', '/')
sys.path.insert(0, ROOT + '/tools')
import codegen_batch8  # noqa: E402
import dot_merge  # noqa: E402
import fma_single  # noqa: E402
import fnm_sign  # noqa: E402
import pch_neon_shuffles  # noqa: E402
import single_floats  # noqa: E402
import vec_cvt_fixed  # noqa: E402
import vmx_float_macros  # noqa: E402

DKP = os.environ.get('DEVKITPRO_PC', 'C:/devkitPro')
BIN = DKP + '/devkitA64/bin'
# CMake option -> (the define it gives, given when the option is)
OPTIONS = {'SASRT_VMX_FAST_ESTIMATES': ('REX_VMX_FAST_ESTIMATES', 'ON'), 'SASRT_VMX_FUSED_MADD': ('REX_VMX_FUSED_MADD', 'ON'),
           'BLUR_FMADDS_SINGLE': ('REX_FMADDS_DOUBLE_ROUNDING', 'OFF'), 'TW2DE_FNMADD_SIGN': ('REX_FNMADD_SIGN_EXACT', 'ON'),
           'RENUT_VRSQRTEFP_MULX': ('REX_VRSQRTEFP_SELECT', 'OFF'), 'RENUT_RSQRT_ONE_STEP': ('REX_RSQRT_ONE_STEP', 'ON'),
           'SSASR_RELAXED_FLOATS': ('REX_SSASR_SINGLE_LOOSE -DREX_VMX_ESTIMATE_ONE_STEP', 'ON'), 'BANJO_GEN_SINGLE_FLOATS': ('REX_SINGLE_FLOATS_OFF', 'OFF')}

HEAD = r'''
#include <simde/x86/sse4.1.h>
#include <simde/x86/avx.h>
#include <cmath>
#include <cstdint>
#include <rex/ppc/diet_ops.h>
#include <rex/ppc/intrinsics.h>  // vmx_expte_range_ps
'''
FORMS = r'''
#define L(p) simde_mm_load_ps(p)
#define S(p, v) simde_mm_store_ps(p, v)
#define JOIN_(a, b) a##b
#define JOIN(a, b) JOIN_(a, b)
#define NAME(n) JOIN(PFX, n)
#define V1(n, E) extern "C" void NAME(n)(float* o, const float* A, long k) { for (long i = 0; i < k; i += 4) { const simde__m128 a = L(A + i); S(o + i, E); } }
#define V3(n, E) extern "C" void NAME(n)(float* o, const float* A, const float* B, const float* C, long k) { for (long i = 0; i < k; i += 4) { const simde__m128 a = L(A + i), b = L(B + i), c = L(C + i); S(o + i, E); } }
#define D3(n, E) extern "C" void NAME(n)(double* o, const double* A, const double* B, const double* C, long k) { for (long i = 0; i < k; ++i) { const double a = A[i], b = B[i], c = C[i]; o[i] = E; } }
#define K1(x) simde_mm_set1_ps(x)
// a game's own rounds behind an estimate, in its instructions
#define ROUND_RSQRT(d, r) ({ const simde__m128 r_ = (r); REX_VMADDFP(r_, REX_VNMSUBFP(simde_mm_mul_ps(d, K1(0.5f)), simde_mm_mul_ps(r_, r_), K1(0.5f)), r_); })
#define ROUND_RE(d, r) ({ const simde__m128 r_ = (r); REX_VMADDFP(r_, REX_VNMSUBFP(d, r_, K1(1.0f)), r_); })
V1(re, REX_VREFP(a))
V1(re1, ROUND_RE(a, REX_VREFP(a)))
V1(rsqrte, REX_VRSQRTEFP(a))
V1(loge, REX_VLOGEFP(a))
V1(norm0, ({ const simde__m128 d = simde_mm_dp_ps(a, a, 0xEF); simde_mm_mul_ps(a, REX_VRSQRTEFP(d)); }))
V1(norm1, ({ const simde__m128 d = simde_mm_dp_ps(a, a, 0xEF); simde_mm_mul_ps(a, ROUND_RSQRT(d, REX_VRSQRTEFP(d))); }))
V1(norm2, ({ const simde__m128 d = simde_mm_dp_ps(a, a, 0xEF); simde_mm_mul_ps(a, ROUND_RSQRT(d, ROUND_RSQRT(d, REX_VRSQRTEFP(d)))); }))
V3(madd, REX_VMADDFP(a, b, c))
V3(nmsub, REX_VNMSUBFP(a, b, c))
V3(dot3, simde_mm_dp_ps(a, b, 0xEF))
V3(dot4, simde_mm_dp_ps(a, b, 0xFF))
V3(dot4sum, REX_DP_SUM(REX_DP_PRODUCTS(a, b, 0xFF)))
V3(dotpair, REX_DP_PAIR2(REX_DP_PRODUCTS(a, b, 0xFF), REX_DP_PRODUCTS(a, c, 0xFF)))
extern "C" void NAME(matrix)(float* o, const float* A, const float* m, long k) {  // m: lane j of the four columns, j = 0..3
  for (long i = 0; i < k; i += 4) S(o + i, REX_MAT_ROW1(L(A + i), L(m), L(m + 4), L(m + 8), L(m + 12)));
}
extern "C" void NAME(maddmatrix)(float* o, const float* A, const float* m, long k) {  // the rows splat by splat, as the XDK's transform does
  for (long i = 0; i < k; i += 4) {
    const simde__m128 a = L(A + i);
    simde__m128 r = simde_mm_mul_ps(simde_mm_permute_ps(a, 0x00), L(m));
    r = REX_VMADDFP(simde_mm_permute_ps(a, 0x55), L(m + 4), r);
    r = REX_VMADDFP(simde_mm_permute_ps(a, 0xAA), L(m + 8), r);
    S(o + i, REX_VMADDFP(simde_mm_permute_ps(a, 0xFF), L(m + 12), r));
  }
}
// vexptefp as sdk/src/codegen/builders/vector.cpp writes it (EXPTE_CONSTANTS: its own, read by the test; EXPTE_RANGE: vmx_expte_range, port 2243)
extern "C" void NAME(expte)(float* o, const float* A, long k) {
  static constexpr float c[] = {EXPTE_CONSTANTS};
  for (long i = 0; i < k; i += 4) {
    const simde__m128 x = L(A + i), n = simde_mm_round_ps(x, SIMDE_MM_FROUND_TO_NEG_INF | SIMDE_MM_FROUND_NO_EXC), f = simde_mm_sub_ps(x, n);
    simde__m128 p = K1(c[0]);
    p = REX_VMADDFP(p, f, K1(c[1])); p = REX_VMADDFP(p, f, K1(c[2])); p = REX_VMADDFP(p, f, K1(c[3])); p = REX_VMADDFP(p, f, K1(c[4])); p = REX_VMADDFP(p, f, K1(c[5]));
    S(o + i, EXPTE_RANGE(x, simde_mm_mul_ps(p, simde_mm_castsi128_ps(simde_mm_slli_epi32(simde_mm_add_epi32(simde_mm_cvttps_epi32(n), simde_mm_set1_epi32(127)), 23)))));
  }
}
extern "C" void NAME(cvts)(float* o, const int* A, long k) { for (long i = 0; i < k; i += 4) S(o + i, REX_VCFSX_N(simde_mm_load_si128((const simde__m128i*)(A + i)), 15)); }
extern "C" void NAME(cvtu)(float* o, const int* A, long k) { for (long i = 0; i < k; i += 4) S(o + i, REX_VCFUX_N(simde_mm_load_si128((const simde__m128i*)(A + i)), 8)); }
D3(fmadds, REX_FMADDS(a, b, c))
D3(fmaddsk, REX_FMADDS_KNOWN(a, b, c))
D3(fnmsubs, REX_FNEG_FUSED(REX_FMADDS(a, b, -c)))
D3(fnmsubsk, REX_FNEG_FUSED(REX_FMADDS_KNOWN(a, b, -c)))
D3(fnmadds, REX_FNEG_FUSED(REX_FMADDS(a, b, c)))
D3(fnmsub, REX_FNEG_FUSED(std::fma(a, b, -c)))
D3(fadds, REX_FADDS(a, b))
D3(fsubs, REX_FSUBS(a, b))
D3(fmuls, REX_FMULS(a, b))
D3(fdivs, REX_FDIVS(a, b))
D3(fsqrts, REX_FSQRTS(a))
D3(fres, double(float(1.0 / a)))
D3(frsqrte, double(float(1.0 / sqrt(a))))
'''

HOST = r'''
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <limits>
#include <random>
#include <string>
#include <vector>
#include "a64_machine.h"
namespace F { extern const a64::Function functions[]; extern const size_t function_count; }
using VF = std::vector<float>;
using VD = std::vector<double>;
static float B(uint32_t u) { return std::bit_cast<float>(u); }
static uint32_t U(float f) { return std::bit_cast<uint32_t>(f); }
static uint64_t U(double f) { return std::bit_cast<uint64_t>(f); }
static int64_t Units(float a, float b) {  // how many floats apart
  const auto k = [](float f) { const int64_t u = U(f) & 0x7FFFFFFF; return U(f) >> 31 ? -u : u; };
  return std::llabs(k(a) - k(b));
}
static Machine* g_machine;
static std::string g_prefix;
template <class T, class I = T> static std::vector<T> Run(const char* name, std::initializer_list<const std::vector<I>*> in, size_t n) {
  alignas(16) static T out[65536 + 8];
  alignas(16) static I a[4][65536 + 8];
  std::vector<T> all;
  for (size_t at = 0; at < n; at += 65536) {
    const size_t k = std::min<size_t>(65536, n - at);
    int j = 0;
    for (const auto* v : in) { std::fill(a[j], a[j] + k + 8, I(1)); std::copy(v->begin() + at, v->begin() + at + k, a[j++]); }
    const std::string f = g_prefix + name;
    if (j == 1) g_machine->Call(f.c_str(), {P(out), P(a[0]), k});
    else g_machine->Call(f.c_str(), {P(out), P(a[0]), P(a[1]), P(a[2]), k});
    all.insert(all.end(), out, out + k);
  }
  return all;
}
static VF Go(const char* n, const VF& a) { return Run<float>(n, {&a}, a.size()); }
static VF Go(const char* n, const VF& a, const VF& b, const VF& c) { return Run<float>(n, {&a, &b, &c}, a.size()); }
static VF Times(const char* n, const VF& a, const float* m) {
  alignas(16) static float in[65536], out[65536], mm[16];
  std::copy(a.begin(), a.end(), in); std::copy(m, m + 16, mm);
  g_machine->Call((g_prefix + n).c_str(), {P(out), P(in), P(mm), a.size()});
  return VF(out, out + a.size());
}
static int g_wrong;          // in the group
static std::string g_first;  // the group's first wrong number
static void Bad(const char* f, ...) {
  char t[256]; va_list v; va_start(v, f); std::vsnprintf(t, sizeof(t), f, v); va_end(v);
  if (!g_wrong++) g_first = t;
}
static float Sum4(float a, float b, float c, float d) { return (a + b) + (c + d); }

static double g_most[4];  // what a group measured, for its line
static void Reciprocal() {
  VF x, y;
  for (int e = -125; e <= 125; ++e) for (float s : {1.f, -1.f}) x.push_back(std::ldexp(s, e));
  VF o = Go("re", x), o1 = Go("re1", x);
  for (size_t i = 0; i < x.size(); ++i) if (o[i] != 1 / x[i] || o1[i] != 1 / x[i]) Bad("vrefp(%g) = %.9g, with a round %.9g", x[i], o[i], o1[i]);
  x.clear();
  for (int n = 1; n <= 65536; ++n) x.push_back(float(n));
  for (int n = 1; n < 32768; ++n) x.push_back(n / 32767.f);
  for (int n = 1; n < 256; ++n) x.push_back(n / 255.f);
  for (uint32_t u = U(1.f); u < U(2.f); u += 61) x.push_back(B(u));
  for (float v : x) y.push_back(-v);
  o = Go("re", x), o1 = Go("re1", x);
  const VF m = Go("re", y);
  for (size_t i = 0; i < x.size(); ++i) {
    g_most[0] = std::max(g_most[0], double(Units(o[i], 1 / x[i])));
    if (Units(o[i], 1 / x[i]) > 1) Bad("vrefp(%.9g) = %.9g, not %.9g", x[i], o[i], 1 / x[i]);
    if (i < 65536 && o1[i] != 1 / x[i]) Bad("vrefp(%.9g) with a round = %.9g, not %.9g", x[i], o1[i], 1 / x[i]);
    if (m[i] != -o[i]) Bad("vrefp(-%.9g) is not the negation", x[i]);
  }
}
static void Root() {
  VF x;
  for (int e = -124; e <= 126; e += 2) x.push_back(std::ldexp(1.f, e));
  VF o = Go("rsqrte", x);
  for (size_t i = 0; i < x.size(); ++i) if (o[i] != 1 / std::sqrt(x[i])) Bad("vrsqrtefp(%g) = %.9g", x[i], o[i]);
  x.clear();
  for (int n = 1; n <= 4096; ++n) x.push_back(float(n) * n);
  for (uint32_t u = U(1.f); u < U(4.f); u += 61) x.push_back(B(u));
  o = Go("rsqrte", x);
  for (size_t i = 0; i < x.size(); ++i) {
    g_most[0] = std::max(g_most[0], double(Units(o[i], 1 / std::sqrt(x[i]))));
    if (Units(o[i], 1 / std::sqrt(x[i])) > 3) Bad("vrsqrtefp(%.9g) = %.9g, not %.9g", x[i], o[i], 1 / std::sqrt(x[i]));
  }
}
static void Normal() {  // a vector along an axis has the length 1
  for (const char* f : {"norm0", "norm1", "norm2"}) {
    VF x, v;
    for (int e = -40; e <= 40; ++e) x.push_back(std::ldexp(1.f, e));
    const size_t exact = x.size() + 7;
    for (float t : {3.f, 5.f, 6.f, 7.f, 9.f, 10.f, 100.f}) x.push_back(t);
    for (int n = 1; n <= 2048; ++n) x.push_back(float(n));
    for (int n = 1; n <= 255; ++n) x.push_back(n / 255.f);
    for (int k = 1; k < 4; ++k) for (float t : x) for (int j = 0; j < 4; ++j) v.push_back(j == k ? (k & 1 ? t : -t) : j ? 0.f : 1.f);
    const VF o = Go(f, v);
    for (size_t i = 0; i < v.size(); i += 4) {
      const size_t k = 1 + i / 4 / x.size(), n = i / 4 % x.size();
      const float want = k & 1 ? 1.f : -1.f, off = std::fabs(o[i + k] - want);
      g_most[0] = std::max(g_most[0], double(off));
      if (off > 0x1p-23f || (n < exact && off != 0)) Bad("%s: (%.9g on one axis) has the length %.9g", f, x[n], o[i + k]);
      for (size_t j = 1; j < 4; ++j) if (j != k && o[i + j] != 0) Bad("%s: a zero became %g", f, o[i + j]);
    }
  }
}
static void Logarithm() {
  VF x;
  for (int e = -126; e <= 127; ++e) x.push_back(std::ldexp(1.f, e));
  VF o = Go("loge", x);
  for (size_t i = 0; i < x.size(); ++i) if (o[i] != float(int(i) - 126)) Bad("vlogefp(2^%d) = %.9g", int(i) - 126, o[i]);
  x.clear();
  for (uint32_t u = U(0.5f); u < U(2.f); u += 41) x.push_back(B(u));
  o = Go("loge", x);
  for (size_t i = 0; i < x.size(); ++i) {
    const double off = std::fabs(o[i] - std::log2(double(x[i])));
    g_most[0] = std::max(g_most[0], off);
    if (off > 1.5e-7) Bad("vlogefp(%.9g) = %.9g", x[i], o[i]);
  }
}
static void Power() {
  VF x;
  for (int e = -126; e <= 127; ++e) x.push_back(float(e));
  VF o = Go("expte", x);
  for (size_t i = 0; i < x.size(); ++i) if (o[i] != std::ldexp(1.f, int(i) - 126)) Bad("vexptefp(%g) = %.9g", x[i], o[i]);
  x.clear();
  for (int i = -8192; i < 8192; ++i) x.push_back(i / 1021.f);
  o = Go("expte", x);
  for (size_t i = 0; i < x.size(); ++i) {
    const double off = std::fabs(o[i] / std::exp2(double(x[i])) - 1);
    g_most[0] = std::max(g_most[0], off);
    if (off > 2.5e-7) Bad("vexptefp(%.9g) = %.9g", x[i], o[i]);
  }
  // Port 2243: outside -126 to 128 the 360 gives 0 and +inf, and a NaN only for a NaN. 0 ^ y is 2 ^ -inf.
  const float inf = std::numeric_limits<float>::infinity();
  x = {-126.5f, -127.f, -130.f, -149.f, -200.f, -1000.f, -1e9f, -3e38f, -inf, 128.f, 128.5f, 129.f, 130.f, 200.f, 1e9f, inf, std::nanf(""), 0.f, -0.f, 1.f};
  o = Go("expte", x);
  for (size_t i = 0; i < x.size(); ++i) {
    const bool right = x[i] != x[i] ? o[i] != o[i] : x[i] < -126 ? o[i] == 0 && !std::signbit(o[i]) : x[i] >= 128 ? o[i] == inf : o[i] == std::exp2(x[i]);
    if (!right) Bad("vexptefp(%.9g) = %.9g", x[i], o[i]);
  }
  x.clear();
  for (int n = 1; n < 256; ++n) x.push_back(n / 255.f);
  const VF l = Go("loge", x);
  for (float y : {1.f, 2.2f, 1 / 2.2f, 0.5f, 2.f, 5.f}) {  // x^y of a colour, as a game makes it of the two
    VF t; for (float v : l) t.push_back(v * y);
    o = Go("expte", t);
    if (o[254] != 1) Bad("1 to the power of %g = %.9g", y, o[254]);
    for (int n = 0; n < 255; ++n) if (std::lrint(o[n] * 255) != std::lrint(std::pow(double(x[n]), double(y)) * 255)) Bad("(%d / 255) ^ %g = %.9g", n + 1, y, o[n]);
  }
}
static void MultiplyAdd() {  // one rounding, the 360's; -0 and 0 as there and as on the PC
  std::mt19937 g(2242);
  VF a, b, c;
  const float some[] = {0.f, -0.f, 1.f, -1.f, 2.f, 0.5f, -0.5f, 3.f, 255.f, 1280.f, -720.f, 0x1p-20f, 65536.f};
  for (float x : some) for (float y : some) for (float z : some) a.push_back(x), b.push_back(y), c.push_back(z);
  const size_t whole = a.size();  // (every product exact: the PC's two roundings give the same)
  for (int i = 0; i < 60000; ++i) {
    const auto r = [&] { return B((g() & 0x80000000u) | (100 + g() % 50) << 23 | (g() & 0x7FFFFF)); };
    a.push_back(r()), b.push_back(r()), c.push_back(i % 3 ? r() : a.back() * b.back());
  }
  while (a.size() % 4) a.push_back(1), b.push_back(1), c.push_back(1);
  const VF m = Go("madd", a, b, c), n = Go("nmsub", a, b, c);
  int one = 0;
  for (size_t i = 0; i < a.size(); ++i) {
    const float two = a[i] * b[i] + c[i], ntwo = -(a[i] * b[i] - c[i]);
    if (U(m[i]) != U(std::fma(a[i], b[i], c[i]))) Bad("vmaddfp(%.9g, %.9g, %.9g) = %.9g", a[i], b[i], c[i], m[i]);
    if (U(n[i]) != U(-std::fma(a[i], b[i], -c[i]))) Bad("vnmsubfp(%.9g, %.9g, %.9g) = %.9g", a[i], b[i], c[i], n[i]);
    if (i < whole && (U(m[i]) != U(two) || U(n[i]) != U(ntwo))) Bad("exact products (%g, %g, %g): not the PC's", a[i], b[i], c[i]);
    one += i >= whole && m[i] != two;
  }
  g_most[0] = 100. * one / double(a.size() - whole);
  // The nearest thing to port 2044's fault that stays: a point on the near plane, z * m33 + m43 with m43 = -(near * m33). The PC rounds the product and gets 0;
  // one rounding, here and on the 360, keeps what that product lost, half of the time below 0.
  a.clear(), b.clear(), c.clear();
  for (int i = 1; i <= 1000; ++i) for (int back : {100, 1000, 5000, 10000}) { const float z = i / 100.f, k = 1.f / (back - z); a.push_back(z), b.push_back(k), c.push_back(-z * k); }
  const VF z = Go("madd", a, b, c);
  int below = 0;
  for (size_t i = 0; i < z.size(); ++i) {
    below += z[i] < 0, g_most[2] = std::max(g_most[2], double(std::fabs(z[i])));
    if (std::fabs(z[i]) > a[i] * b[i] * 0x1p-24f) Bad("a point on the near plane %g has the depth %.9g", a[i], z[i]);
  }
  g_most[1] = 100. * below / double(z.size());
}
static void Matrix() {  // sums of products: every one with its own rounding, as x86's dpps; an identity and a screen's matrix
  std::mt19937 g(2242);
  std::uniform_real_distribution<float> r(-300.f, 300.f);
  VF a, b, c;
  for (int i = 0; i < 40000; ++i) a.push_back(r(g)), b.push_back(r(g)), c.push_back(r(g));
  const VF d3 = Go("dot3", a, b, c), d4 = Go("dot4", a, b, c), s4 = Go("dot4sum", a, b, c), pair = Go("dotpair", a, b, c);
  for (size_t i = 0; i < a.size(); i += 4) {
    float p[4], q[4];
    for (int j = 0; j < 4; ++j) p[j] = a[i + j] * b[i + j], q[j] = a[i + j] * c[i + j];
    const float three = Sum4(0.f, p[1], p[2], p[3]), four = Sum4(p[0], p[1], p[2], p[3]), other = Sum4(q[0], q[1], q[2], q[3]);
    for (int j = 0; j < 4; ++j) {
      if (U(d3[i + j]) != U(three)) Bad("a dot product of three: %.9g, not %.9g", d3[i + j], three);
      if (U(d4[i + j]) != U(four) || U(s4[i + j]) != U(four)) Bad("a dot product of four: %.9g and %.9g, not %.9g", d4[i + j], s4[i + j], four);
      if (U(pair[i + j]) != U(j & 1 ? other : four)) Bad("two dot products at once: %.9g", pair[i + j]);
    }
  }
  for (int k = 0; k < 64; ++k) {  // any matrix: the sums a dot product of each column would give
    alignas(16) float m[16];
    for (float& f : m) f = r(g);
    const VF v(a.begin() + k * 64, a.begin() + k * 64 + 64), o = Times("matrix", v, m);
    for (size_t i = 0; i < v.size(); ++i) {
      const float* w = &v[i & ~size_t(3)];
      const size_t j = i & 3;
      const float want = Sum4(w[0] * m[j], w[1] * m[4 + j], w[2] * m[8 + j], w[3] * m[12 + j]);
      if (U(o[i]) != U(want)) Bad("a matrix's row: %.9g, not %.9g", o[i], want);
    }
  }
  const float unit[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  VF at;
  for (int x = 0; x <= 1280; x += 16) for (int y = 0; y <= 720; y += 48) for (float z : {0.f, 1.f}) at.insert(at.end(), {float(x), float(y), z, 1.f});
  for (const char* f : {"matrix", "maddmatrix"}) {
    const VF same = Times(f, at, unit);
    for (size_t i = 0; i < at.size(); ++i) if (same[i] != at[i]) Bad("%s: an identity made %.9g of %.9g", f, same[i], at[i]);
    for (float width : {640.f, 1024.f, 1280.f, 1920.f}) {
      const float m[16] = {2 / width, 0, 0, 0, 0, -2 / 720.f, 0, 0, 0, 0, 1, 0, -1, 1, 0, 1};  // screen to clip space, depth 0..1
      const VF o = Times(f, at, m);
      for (size_t i = 0; i < at.size(); i += 4) {
        if (U(o[i + 2]) != U(at[i + 2]) || o[i + 3] != 1) Bad("%s: a screen's matrix made z %.9g, w %.9g of z %g, w 1", f, o[i + 2], o[i + 3], at[i + 2]);
        const float want = f[1] == 'a' && f[0] == 'm' && f[3] == 'r' ? Sum4(at[i] * m[0], at[i + 1] * 0.f, at[i + 2] * 0.f, -1.f) : at[i] * m[0] - 1.f;
        g_most[0] = std::max(g_most[0], double(std::fabs(o[i] - want)));
        if (std::fabs(o[i] - want) > 0x1p-23f) Bad("%s: x %g of %g gave %.9g, not %.9g", f, at[i], width, o[i], want);
      }
    }
  }
}
static void Scalar() {  // the singles of the FPU: the PC build's bits
  std::mt19937 g(2242);
  VD a, b, c;
  const double some[] = {0., -0., 1., -1., 2., 0.5, 3., 255., 1280., -720., 1 / 3.f, 1 / 255.f, 1 / 32767.f, 0x1p-20, 16777216., HUGE_VAL};
  for (double x : some) for (double y : some) for (double z : some) a.push_back(x), b.push_back(y), c.push_back(z);
  for (double z : {0x1p-60, -0x1p-60}) for (double x : {1 + 0x1p-12, 1 + 0x3p-12}) a.push_back(x), b.push_back(x), c.push_back(z);  // a tie of two singles and a hair: rounded once
  for (int i = 0; i < 40000; ++i) {
    const auto r = [&] { return double(B((g() & 0x80000000u) | (100 + g() % 50) << 23 | (g() & 0x7FFFFF))); };
    a.push_back(r()), b.push_back(r()), c.push_back(i % 3 ? r() : double(float(a.back() * b.back())));
  }
  const size_t singles = a.size();
  for (int i = 0; i < 20000; ++i) {  // fmadds of doubles that are no singles: rounded in double first
    const auto r = [&] { return std::ldexp(double(g()) * 4294967296. + g(), -64 + int(g() % 20)); };
    a.push_back(r()), b.push_back(r()), c.push_back(r());
  }
  const auto go = [&](const char* f) { return Run<double>(f, {&a, &b, &c}, a.size()); };
  const auto same = [](double x, double y) { return U(x) == U(y) || (x != x && y != y); };
  const auto fused = [&](size_t i, double z) { return i < singles ? double(std::fmaf(float(a[i]), float(b[i]), float(z))) : double(float(std::fma(a[i], b[i], z))); };
  struct { const char* name; bool any; double (*f)(double, double); } plain[] = {
      {"fadds", false, [](double x, double y) { return double(float(x + y)); }}, {"fsubs", false, [](double x, double y) { return double(float(x - y)); }},
      {"fmuls", false, [](double x, double y) { return double(float(x * y)); }}, {"fdivs", false, [](double x, double y) { return double(float(x / y)); }},
      {"fsqrts", false, [](double x, double) { return double(float(std::sqrt(x))); }}, {"fres", true, [](double x, double) { return double(float(1.0 / x)); }},
      {"frsqrte", true, [](double x, double) { return double(float(1.0 / std::sqrt(x))); }}};
  for (const auto& p : plain) {
    const VD o = go(p.name);
    for (size_t i = 0; i < (p.any ? a.size() : singles); ++i) if (!same(o[i], p.f(a[i], b[i]))) Bad("%s(%.17g, %.17g) = %.17g, not %.17g", p.name, a[i], b[i], o[i], p.f(a[i], b[i]));
  }
  const VD ma = go("fmadds"), mk = go("fmaddsk"), ns = go("fnmsubs"), nk = go("fnmsubsk"), na = go("fnmadds"), nd = go("fnmsub");
  for (size_t i = 0; i < a.size(); ++i) {
    const double m = fused(i, c[i]), n = -fused(i, -c[i]);
    if (!same(ma[i], m) || !same(na[i], -m)) Bad("fmadds(%.17g, %.17g, %.17g) = %.17g, not %.17g", a[i], b[i], c[i], ma[i], m);
    if (!same(ns[i], n)) Bad("fnmsubs(%.17g, %.17g, %.17g) = %.17g, not %.17g", a[i], b[i], c[i], ns[i], n);
    if (i < singles && (!same(mk[i], m) || !same(nk[i], n))) Bad("fmadds of known singles (%.17g, %.17g, %.17g) = %.17g", a[i], b[i], c[i], mk[i]);
    // fnmsub (double): the compiler's FMSUB gives +0 where the 360 and the PC give -0 (port 144: TW2DE_FNMADD_SIGN); the number is held, the zeros counted
    const double d = -std::fma(a[i], b[i], -c[i]);
    if (!same(nd[i], d)) { if (nd[i] == 0 && d == 0) ++g_most[0]; else Bad("fnmsub(%.17g, %.17g, %.17g) = %.17g", a[i], b[i], c[i], nd[i]); }
  }
}
static void Convert() {
  std::mt19937 g(2242);
  std::vector<int> x;
  for (int i = -40000; i < 40000; ++i) x.push_back(i);
  for (int i = 0; i < 31; ++i) for (int d : {-1, 0, 1}) x.push_back((1 << i) + d), x.push_back(-(1 << i) + d);
  for (int i = 0; i < 40000; ++i) x.push_back(int(g()));
  while (x.size() % 4) x.push_back(0);
  const VF s = Run<float, int>("cvts", {&x}, x.size()), u = Run<float, int>("cvtu", {&x}, x.size());
  for (size_t i = 0; i < x.size(); ++i) {
    if (U(s[i]) != U(float(x[i]) * 0x1p-15f)) Bad("vcfsx(%d, 15) = %.9g", x[i], s[i]);
    if (U(u[i]) != U(float(uint32_t(x[i])) * 0x1p-8f)) Bad("vcfux(%u, 8) = %.9g", uint32_t(x[i]), u[i]);
  }
}
static void Edges() {  // 0, -0, infinity and what the flush mode reads as 0
  const float inf = HUGE_VALF, small = B(0x000116C2);
  const VF x = {0.f, -0.f, inf, small, 0.f, inf, small, 1.f};
  const VF r = Go("re", x), q = Go("rsqrte", x), l = Go("loge", x);
  if (r[0] != inf || r[1] != -inf || U(r[2]) != 0 || r[3] != inf) Bad("vrefp of 0, -0, inf, a denormal: %g %g %g %g", r[0], r[1], r[2], r[3]);
  if (q[0] != inf || q[1] != -inf || U(q[2]) != 0 || q[3] != inf) Bad("vrsqrtefp of 0, -0, inf, a denormal: %g %g %g %g", q[0], q[1], q[2], q[3]);
  if (l[0] != -inf || l[1] != -inf || l[2] != inf || l[3] != -inf) Bad("vlogefp of 0, -0, inf, a denormal: %g %g %g %g", l[0], l[1], l[2], l[3]);
}

int main(int argc, char** argv) {
  Machine machine(argv[1], F::functions, F::function_count);
  g_machine = &machine;
  _mm_setcsr(_mm_getcsr() | 0x8040);  // the game's flush mode
  const struct { const char* name; void (*f)(); const char* most; } groups[] = {
      {"vrefp", Reciprocal, "at most %g units from 1 / x"}, {"vrsqrtefp", Root, "at most %g units from 1 / sqrt(x)"}, {"normalise", Normal, "a length at most %g from 1"},
      {"vlogefp", Logarithm, "at most %.3g from log2(x)"}, {"vexptefp", Power, "at most %.3g of the number from 2^x"},
      {"vmaddfp", MultiplyAdd, "one rounding, the 360's; %.1f%% of random numbers differ from the PC's two; a point on the near plane is below 0 in %.0f%% (PC: 0), at most %.2g"}, {"matrix", Matrix, "a screen's x at most %.3g from the PC's"},
      {"scalar", Scalar, "the PC's bits; fnmsub gives +0 for -0 in %g cases"}, {"convert", Convert, "the PC's bits"}, {"edges", Edges, "as the PC"}};
  for (int i = 2; i < argc; ++i) {
    g_prefix = std::string(argv[i]) + "_";
    for (const auto& g : groups) {
      g_wrong = 0, g_first.clear(), g_most[0] = g_most[1] = g_most[2] = 0;
      g.f();
      if (i == 2) { char t[240]; std::snprintf(t, sizeof(t), g.most, g_most[0], g_most[1], g_most[2]); std::printf("%s|%s|%d|%s|%s\n", argv[i], g.name, g_wrong, t, g_first.c_str()); }
      else std::printf("%s|%s|%d||%s\n", argv[i], g.name, g_wrong, g_first.c_str());
    }
  }
}
'''

bad = 0


def check(ok, what):
    global bad
    print('%s  %s' % ('ok  ' if ok else 'FAIL', what))
    bad += not ok


def replaced(text, old, new):
    if text.count(old) < 1:
        raise SystemExit('special_numbers_test: a planted fault finds its text no more: ' + old[:80])
    return text.replace(old, new)


def main():
    work = sys.argv[sys.argv.index('--work') + 1] if '--work' in sys.argv else None
    cmake = open(ROOT + '/app/CMakeLists.txt', encoding='utf-8').read()
    defines = ['-DREX_FPCR_ONE_MODE', '-DREX_NX_SNAN_PASS']
    for option, (define, when) in OPTIONS.items():
        m = re.search(r'option\(%s "[^"]*" (ON|OFF)\)' % option, cmake)
        if not m or define.split()[0] not in cmake:
            check(False, 'CMake option %s (%s) not found' % (option, define))
        elif m[1] == when:
            defines += ('-D' + define).split()
    print('the defaults give: ' + ' '.join(d[2:] for d in defines))
    vector = open(ROOT + '/sdk/src/codegen/builders/vector.cpp', encoding='utf-8').read()
    m = re.search(r'simde_mm_set1_ps\((1\.8775767e-3f)\)', vector)
    constants = re.findall(r'simde_mm_set1_ps\(([\d.e+-]+f)\)', vector[m.start():m.start() + 1500])[:6] if m else []
    check(len(constants) == 6 and constants[-1] == '1.0f', "vexptefp's six constants read from the generator: " + ' '.join(constants))
    config = open(ROOT + '/sdk/src/codegen/config.cpp', encoding='utf-8').read()
    m = re.search(r'toml\["vmx_expte_range"\]\.value_or\((true|false)\)', config)
    check(bool(m), 'the default of vmx_expte_range read from the generator: ' + (m[1] if m else 'not found'))
    ranged = '\n#define EXPTE_RANGE(x, estimate) ' + ('rex::ppc::vmx_expte_range_ps(x, estimate)' if m and m[1] == 'true' else '(estimate)')

    clang = shutil.which('clang++') or DKP + '/msys2/clang64/bin/clang++.exe'
    gcc = BIN + '/aarch64-none-elf-g++.exe'
    if os.name != 'nt' or not os.path.exists(gcc) or not os.path.exists(clang):
        print('special_numbers_test: no devkitA64 or no clang++: the numbers skipped')
        return 1 if bad else 0
    os.environ['PATH'] = BIN + os.pathsep + os.path.dirname(clang) + os.pathsep + os.environ['PATH']
    fmadds = fma_single.MACROS
    if codegen_batch8._I349_OLD in fmadds:
        fmadds = fmadds.replace(codegen_batch8._I349_OLD, codegen_batch8._I349_NEW)
    good = (HEAD + pch_neon_shuffles.BLOCK + '\n' + vmx_float_macros.MACROS + single_floats.MACROS + fmadds + fnm_sign.MACROS + vec_cvt_fixed.MACROS + dot_merge.MACROS +
            ranged + '\n#define EXPTE_CONSTANTS ' + ', '.join(constants) + FORMS)
    # name -> (text, flags, the groups that have to find it)
    build = {
        'good': (good, [], ()),
        'onestep': (good, ['-DREX_RSQRT_ONE_STEP'], ('vrsqrtefp', 'normalise')),  # port 2044
        'relaxed': (good, ['-DREX_VMX_ESTIMATE_ONE_STEP'], ('vrefp', 'vrsqrtefp', 'normalise')),
        'nomulx': (replaced(good, 'vmulxq_f32', 'vmulq_f32'), [], ('edges',)),
        'nmsubsign': (replaced(good, 'vnegq_f32(vfmaq_f32(vnegq_f32(simde__m128_to_neon_f32(c)),', '(vfmsq_f32((simde__m128_to_neon_f32(c)),'), [], ('vmaddfp',)),
        'joined': (good, ['-ffp-contract=fast'], ('matrix',)),
        'log': (replaced(good, '1.442694783e+00f', '1.442697783e+00f'), [], ('vlogefp',)),
        'logone': (replaced(good, 'vaddq_f32(vcvtq_f32_s32(e), vmulq_f32(p, t))', 'vfmaq_f32(vaddq_f32(vcvtq_f32_s32(e), vdupq_n_f32(6e-8f)), p, t)'), [], ('vlogefp',)),
        'exp': (replaced(good, ', 1.0f\n', ', 0.99999994f\n'), [], ('vexptefp',)),
        'norange': (replaced(good, 'EXPTE_RANGE(x, estimate) rex::ppc::vmx_expte_range_ps(x, estimate)', 'EXPTE_RANGE(x, estimate) (estimate)'), [], ('vexptefp',)),  # before port 2243
        'doubled': (good, ['-DREX_FMADDS_DOUBLE_ROUNDING'], ('scalar',)),
        'loose': (good, ['-DREX_SSASR_SINGLE_LOOSE'], ('scalar',)),
        'fixed': (replaced(good, 'VcfsxN<n>(x)', 'VcfsxN<n - 1>(x)'), [], ('convert',)),
    }
    flags = ('-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -ftls-model=local-exec -fPIE -D__SWITCH__ -DNX -D_GNU_SOURCE -Wno-psabi -O3 -DNDEBUG -std=gnu++23 '
             '-mearly-ra=none -mno-outline-atomics -fno-strict-aliasing -fno-math-errno -fomit-frame-pointer -w').split()
    include = ['-I' + ROOT + '/sdk/include', '-I' + ROOT + '/sdk/thirdparty/simde']
    tmp = (work or tempfile.mkdtemp(prefix='special_numbers_')).replace('\\', '/')
    os.makedirs(tmp, exist_ok=True)

    def run(*command):
        r = subprocess.run(command, capture_output=True, text=True)
        if r.returncode:
            raise SystemExit('failed: ' + ' '.join(command)[:400] + '\n' + (r.stdout + r.stderr)[-3000:])
        return r.stdout

    def side(name):
        text, extra, _ = build[name]
        open('%s/%s.cpp' % (tmp, name), 'w', newline='\n').write(text)
        contract = [] if any('ffp-contract' in e for e in extra) else ['-ffp-contract=off']
        run(gcc, *flags, *contract, *defines, *extra, '-DPFX=%s_' % name, *include, '-c', '%s/%s.cpp' % (tmp, name), '-o', '%s/%s.o' % (tmp, name))
    try:
        with concurrent.futures.ThreadPoolExecutor(3) as pool:
            list(pool.map(side, build))
        nm = BIN + '/aarch64-none-elf-nm.exe'
        objects = ['%s/%s.o' % (tmp, n) for n in build]
        listed = [line.split() for line in run(nm, *objects).splitlines()]
        roots = [w[2] for w in listed if len(w) == 3 and w[1] == 'T']
        outside = sorted({w[1] for w in listed if len(w) == 2 and w[0] == 'U'} - set(roots))  # log2f of the exact form, not called; what a denormal calls
        open(tmp + '/stubs.s', 'w', newline='\n').write(''.join('.globl %s\n%s: brk #0\n' % (n, n) for n in outside))
        run(gcc, '-c', tmp + '/stubs.s', '-o', tmp + '/stubs.o')
        run(gcc, '-nostartfiles', '-nostdlib', '-static', '-no-pie', '-Wl,--no-warn-mismatch', '-Wl,-Ttext-segment=0x200000000', '-Wl,-e,0', '-Wl,--defsym=__tls_start=0', *objects,
            tmp + '/stubs.o', '-o', tmp + '/side.elf')
        run(sys.executable, HERE + '/a64_on_pc.py', tmp + '/side.elf', 'F', tmp + '/gen.cpp', *roots)
        open(tmp + '/host.cpp', 'w', newline='\n').write(HOST)
        host = ['-O1', '-std=c++20', '-mfma', '-msse4.2', '-ffp-contract=off', '-fno-strict-aliasing', '-fwrapv', '-w', '-I' + HERE]
        with concurrent.futures.ThreadPoolExecutor(2) as pool:
            list(pool.map(lambda f: run(clang, *host, '-c', '%s/%s.cpp' % (tmp, f), '-o', '%s/%s.obj' % (tmp, f)), ('host', 'gen')))
        run(clang, '-static', tmp + '/host.obj', tmp + '/gen.obj', '-o', tmp + '/special.exe')
        found = {}
        for line in run(tmp + '/special.exe', tmp + '/side.elf', *build).splitlines():
            name, group, wrong, most, first = line.split('|', 4)
            found.setdefault(name, {})[group] = (int(wrong), first)
            if name == 'good':
                check(wrong == '0', '%-9s  %s%s' % (group, most, '; %s wrong, the first: %s' % (wrong, first) if wrong != '0' else ''))
        check(len(found.get('good', {})) == 10, 'ten groups ran')
        for name, (_, _, groups) in build.items():
            if name != 'good':
                missed = [g for g in groups if not found.get(name, {}).get(g, (0,))[0]]
                check(not missed, 'planted %-9s found by %s (%s)' % (name, ', '.join(groups), found[name][groups[0]][1]) if not missed else 'planted %s NOT found by %s' % (name, ', '.join(missed)))
    finally:
        if not work:
            shutil.rmtree(tmp, ignore_errors=True)
    print('%d failures' % bad)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
