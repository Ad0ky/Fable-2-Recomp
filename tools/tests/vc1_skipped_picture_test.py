#!/usr/bin/env python3
"""Port 2278 (devilmc-nx, 2026-12-30): a skipped P picture of VC-1's advanced profile swaps the decoder's two reference pictures, as Microsoft's decoder
does, where FFmpeg repeats the newer one (sdk/thirdparty/FFmpeg/libavcodec/vc1dec.c, RENUT_VC1_SKIP_SWAPS).
Builds our libavutil and libavcodec as a port with RENUT_VC1_DECODER has them, vc1dec.c both ways, and decodes streams made here: the headers written by
hand, the macroblocks random bits (only the streams the decoder finds no fault in are looked at). No movie is needed.
  python tools/tests/vc1_skipped_picture_test.py      (needs clang; else it says "skipped"; about a minute)"""
import concurrent.futures, os, re, shutil, subprocess, sys, tempfile
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))).replace('\\', '/')
THIRD = ROOT + '/sdk/thirdparty'; FF = THIRD + '/FFmpeg'
def tool(n):
    p = shutil.which(n)
    if not p and os.path.exists('C:/devkitPro/msys2/clang64/bin/%s.exe' % n): p = 'C:/devkitPro/msys2/clang64/bin/%s.exe' % n
    if not p: print('vc1_skipped_picture_test: skipped (no %s)' % n); sys.exit(0)
    return p
CC, CXX, AR = tool('clang'), tool('clang++'), tool('llvm-ar')
CMAKE = open(THIRD + '/CMakeLists.txt', encoding='utf-8').read()

def sources():
    """The files the CMake lists name for libavutil and libavcodec on this PC (ffmpeg_named_decoders_test.py's)."""
    s = []
    for m in re.finditer(r'(?:add_library|target_sources)\((libavutil|libavcodec)\s+(?:STATIC|PRIVATE)(.*?)\n\s*\)', CMAKE, re.S):
        guard = re.findall(r'\n(if\([^\n]*\)|endif\(\))', CMAKE[:m.start()]); g = guard[-1] if guard else ''
        if 'ARM64' in g or ('WIN32' in g and os.name != 'nt'): continue
        s += re.findall(r'\$\{FFMPEG_DIR\}/(\S+\.c)\b', m[2])
    return sorted(set(s))

MAIN = r"""
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
extern "C" {
#include <libavcodec/avcodec.h>
}
using Bytes = std::vector<uint8_t>;
struct Bits {
  Bytes b; int n = 0;
  void Put(uint32_t v, int bits) { while (bits--) { if (!(n & 7)) b.push_back(0); b.back() |= uint8_t((v >> bits & 1) << (7 - (n++ & 7))); } }
};
static int g_faults = 0;
static void Log(void*, int level, const char*, va_list) { g_faults += level <= AV_LOG_ERROR; }
static Bytes Header() {
  Bits s, e;
  s.Put(3, 2); s.Put(0, 3); s.Put(1, 2); s.Put(0, 3); s.Put(0, 5); s.Put(0, 1);  // advanced, level, 4:2:0
  s.Put(64 / 2 - 1, 12); s.Put(48 / 2 - 1, 12);
  s.Put(0, 4); s.Put(1, 1); s.Put(0, 3); s.Put(1, 1);  // no pulldown, interlace, counter, interpolation flag; no PsF, display, HRD
  e.Put(1, 2); e.Put(0, 2); e.Put(1, 1); e.Put(1, 1); e.Put(0, 1); e.Put(0, 2); e.Put(1, 1); e.Put(0, 1); e.Put(0, 2); e.Put(0, 3); e.Put(1, 1);
  Bytes h = {0, 0, 1, 0x0F};
  h.insert(h.end(), s.b.begin(), s.b.end());
  h.insert(h.end(), {0, 0, 1, 0x0E});
  h.insert(h.end(), e.b.begin(), e.b.end());
  h.resize(std::max<size_t>(h.size(), 20), 0x80);
  return h;
}
// One picture: its type's bits, then random ones (no byte 0, so that no start code comes about).
static Bytes Picture(char type, uint64_t seed) {
  if (type == 'S') return {0xF0};
  Bytes b(3000);
  for (uint8_t& x : b) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; x = uint8_t(1 + seed % 255); }
  b[0] = type == 'I' ? uint8_t(0xC0 | (b[0] & 0x1F)) : uint8_t(b[0] & 0x7F);
  // I: 110, rounding 1, quantizer 5: P: 0, the same (then what the seed says)
  return b;
}
// The pictures that come out, in order ("" when the decoder found a fault in the stream).
static std::vector<std::string> Decode(const std::string& types, const std::vector<uint64_t>& seeds) {
  AVCodecContext* c = avcodec_alloc_context3(avcodec_find_decoder(AV_CODEC_ID_VC1));
  if (!c) { std::puts("no VC-1 decoder"); std::exit(1); }
  const Bytes h = Header();
  c->width = c->coded_width = 64; c->height = c->coded_height = 48; c->thread_count = 1;
  c->extradata_size = int(h.size());
  c->extradata = static_cast<uint8_t*>(av_mallocz(h.size() + AV_INPUT_BUFFER_PADDING_SIZE));
  std::memcpy(c->extradata, h.data(), h.size());
  if (avcodec_open2(c, c->codec, nullptr) < 0) { std::puts("does not open"); std::exit(1); }
  std::vector<std::string> out;
  AVPacket* packet = av_packet_alloc();
  AVFrame* f = av_frame_alloc();
  g_faults = 0;
  for (size_t i = 0; i <= types.size(); ++i) {
    if (i < types.size()) {
      const Bytes b = Picture(types[i], seeds[i]);
      av_new_packet(packet, int(b.size()));
      std::memcpy(packet->data, b.data(), b.size());
      g_faults += avcodec_send_packet(c, packet) < 0;
      av_packet_unref(packet);
    } else {
      avcodec_send_packet(c, nullptr);
    }
    while (avcodec_receive_frame(c, f) >= 0) {
      std::string p;
      for (int k = 0; k < 3; ++k)
        for (int y = 0; y < (k ? 24 : 48); ++y) p.append(reinterpret_cast<char*>(f->data[k]) + ptrdiff_t(y) * f->linesize[k], k ? 32 : 64);
      out.push_back(p);
      av_frame_unref(f);
    }
  }
  av_frame_free(&f); av_packet_free(&packet); avcodec_free_context(&c);
  return g_faults ? std::vector<std::string>() : out;
}
int main(int, char** argv) {
  const bool swaps = argv[1][0] == '1';
  av_log_set_callback(Log);
  int looked = 0, bad = 0, drawn = 0;
  uint64_t seed = 0x9E3779B97F4A7C15ull;
  auto next = [&] { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed | 1; };
  // An I and P pictures the decoder reads without a fault, each alone on the I.
  for (int round = 0; round < 4000 && looked < 12; ++round) {
    const uint64_t i = next(), p = next(), q = next();
    const auto a = Decode("IP", {i, p}), b = Decode("IQ", {i, q});
    if (a.size() != 2 || b.size() != 2 || a[0] == a[1] || b[0] == b[1] || a[1] == b[1]) continue;
    const auto pq = Decode("IPQ", {i, p, q});
    if (pq.size() != 3 || pq[2] == b[1]) continue;
    // (nor one whose second P picture shows FFmpeg's own leftovers of the first: random bits have intra blocks beside others, whose predicted
    // DC values it reads from the picture before)
    const auto again = Decode("IPIQ", {i, p, i, q});
    if (again.size() != 4 || again[3] != b[1]) continue;
    ++looked;
    const std::string &I = a[0], &P = a[1];
    const auto is = [&](const char* what, const std::vector<std::string>& got, const std::vector<std::string>& want) {
      if (got != want) { ++bad; std::printf("wrong: %s (%zu pictures, %zu wanted)\n", what, got.size(), want.size()); }
    };
    is("I P S S S", Decode("IPSSS", {i, p, 0, 0, 0}), swaps ? std::vector<std::string>{I, P, I, P, I} : std::vector<std::string>{I, P, P, P, P});
    const auto older = Decode("IPSQ", {i, p, 0, q});
    is("I P S P: what is shown first", {older.begin(), older.begin() + (older.size() == 4 ? 3 : 0)}, {I, P, swaps ? I : P});
    // (the same leftovers can show here behind a skipped picture where they did not behind an I: the most of the streams have none)
    drawn += older.size() == 4 && older[3] == (swaps ? b[1] : pq[2]);
    is("I P S S P: as if there were none", Decode("IPSSQ", {i, p, 0, 0, q}), swaps ? std::vector<std::string>{I, P, I, P, pq[2]} : std::vector<std::string>{I, P, P, P, pq[2]});
    is("I S P: one reference alone is repeated", Decode("ISP", {i, 0, p}), {I, I, P});
  }
  std::printf("%s: %d streams looked at, %d wrong; the P picture behind a skipped one drawn from the %s one in %d\n",
              swaps ? "ours (the two references swap)" : "FFmpeg's own (the newer one again)", looked, bad, swaps ? "older" : "newer", drawn);
  return bad != 0 || looked < 12 || drawn < 9;
}
"""

with tempfile.TemporaryDirectory() as t:
    t = t.replace('\\', '/'); os.makedirs(t + '/libavcodec')
    for n in ('codec_list.c', 'parser_list.c', 'bsf_list.c'): shutil.copy(THIRD + '/ffmpeg-overlay/' + n, t + '/libavcodec/' + n)
    open(t + '/crtversion.h', 'w').write('/* Visual C++ has this header, a MinGW clang does not; FFmpeg only reads a version from it. */\n')
    inc = ['-I' + t, '-I' + FF, '-I' + FF + ('/compat/atomics/win32' if os.name == 'nt' else '/compat/atomics/gcc')]
    env = dict(os.environ, PATH=os.path.dirname(CC) + os.pathsep + os.environ['PATH'])
    def compile_one(job):
        f, name, more = job; o = t + '/' + name + '.o'
        p = subprocess.run([CC, '-O1', '-w', '-std=gnu11', '-fno-strict-aliasing', '-DHAVE_AV_CONFIG_H', '-D_USE_MATH_DEFINES', '-DRENUT_NAMED_DECODERS_ONLY=0'] +
                           more + inc + ['-c', FF + '/' + f, '-o', o], capture_output=True, text=True, env=env)
        if p.returncode: raise SystemExit('%s does not compile:\n%s' % (f, p.stderr[-1500:]))
        return o
    dec = 'libavcodec/vc1dec.c'
    jobs = [(f, f.replace('/', '_'), []) for f in sources() if f != dec] + [(dec, 'dec1', []), (dec, 'dec0', ['-DRENUT_VC1_SKIP_SWAPS=0'])]
    with concurrent.futures.ThreadPoolExecutor(int(os.environ.get('RT_JOBS', '4'))) as pool: objs = list(pool.map(compile_one, jobs))
    subprocess.run([AR, 'rcs', t + '/ff.a'] + objs[:-2], check=True)
    open(t + '/m.cpp', 'w').write(MAIN); bad = 0
    for swaps, obj in (('1', objs[-2]), ('0', objs[-1])):
        exe = t + '/t%s.exe' % swaps
        p = subprocess.run([CXX, '-O1', '-w', '-std=c++20'] + inc + [t + '/m.cpp', obj, t + '/ff.a', '-o', exe] +
                           (['-lbcrypt', '-static'] if os.name == 'nt' else ['-lm', '-lpthread']), capture_output=True, text=True, env=env)
        if p.returncode: sys.exit(p.stderr[-3000:])
        r = subprocess.run([exe, swaps], capture_output=True, text=True, env=env)
        print(r.stdout.strip()); bad += r.returncode != 0
print('vc1_skipped_picture_test:', 'FAILED' if bad else 'ok'); sys.exit(bad != 0)
