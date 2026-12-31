// Port 2173 (2026-12-30): see pre_pass.h.
#include "renut_engine/gpu/backend/pre_pass.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <iterator>
#include <string>

#include <fmt/format.h>
#include <rex/cvar.h>

#include "renut_engine/gpu/banjo_renut_tuning.h"
#include "renut_engine/gpu/log.h"

#if defined(PLUME_DEKO3D)
#include <plume_deko3d.h>
#endif

REXCVAR_DEFINE_BOOL(renut_pre_pass, false, "Renut",
                    "deko3d renderer: the few opaque draws of a view that hide much are drawn into its depth first, so that what lies behind them is not "
                    "shaded. The GPU counts what each draw covers, a few draws a frame. The same pixels. For a game whose GPU is the limit and that shades "
                    "clearly more than one pixel for each it shows (renut_diag_draw_census_s). Needs renut_stage_own_words and renut_stage_state_words. In-run "
                    "A/B 1311")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_DOUBLE(renut_pre_pass_least, 1.0, "Renut",
                      "renut_pre_pass: the samples a draw has to hide for each of its indices (and 150 more) to be drawn first: less takes more draws, whose "
                      "vertices are all worked out twice")
    .range(0.01, 100.0)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(renut_pre_pass_check, false, "Renut/Debug",
                    "Diagnostic of renut_pre_pass (slower): the GPU counts the samples of each draw in front and of the same draw in the view, and in one "
                    "frame of five the draws go behind their view, where none of their samples may pass. What differs is logged")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace renut::gpu::pre_pass {

#if defined(PLUME_DEKO3D)
[[gnu::cold]] void Apply() {
  plume::Deko3DOptions &o = plume::g_deko3dOptions;
  static const bool on = REXCVAR_GET(renut_pre_pass), check = REXCVAR_GET(renut_pre_pass_check);
  static const float least = float(REXCVAR_GET(renut_pre_pass_least));
  o.prePass = on;
  o.prePassOn = on && banjo::renut_gpu::g_ab_off.load(std::memory_order_relaxed) != 1311;
  o.prePassCheck = check;
  o.prePassLeast = least;
}

void FrameEnds() { plume::Deko3DPrePassFrameEnds(); }

bool HoldsKick() { return plume::Deko3DPrePassHolds(BoundFramebuffer()); }

[[gnu::cold]] void Report() {
  const plume::Deko3DOptions &o = plume::g_deko3dOptions;
  if (!o.prePass)
    return;
  const plume::Deko3DPrePassStats &s = plume::g_deko3dPrePass;
  // Port 2225: one for each 'since' below (there were 9 single ones and room for 8: the last cause's was behind the end, a number out of nowhere).
  static std::array<uint64_t, 9 + plume::Deko3DPrePassStats::kCauses + plume::Deko3DPrePassStats::kTurns> before{};
  uint32_t at = 0;
  const auto since = [&](const std::atomic<uint64_t> &count) {
    const uint64_t now = count.load(std::memory_order_relaxed), n = now - before[at];
    before[at++] = now;
    return n;
  };
  const uint64_t frames = since(s.frames);
  const double per = 1.0 / double(frames ? frames : 1);
  const double groups = double(since(s.groups)) * per, draws = double(since(s.draws)) * per, vertices = double(since(s.vertices)) * per,
               samples = double(since(s.samples)) * per, asked = double(since(s.asked)) * per, unknown = double(since(s.unknown)) * per,
               counted = double(since(s.counted)) * per, refused = double(since(s.refused)) * per;
  static constexpr const char *kCauses[] = {"other targets", "a clear", "a use of the targets", "a write of memory", "a query", "a draw of its own kind",
                                            "a colour that would stay", "the list's end"};
  static_assert(std::size(kCauses) == plume::Deko3DPrePassStats::kCauses);
  std::string ended;
  for (uint32_t i = 0; i < plume::Deko3DPrePassStats::kCauses; ++i)
    ended += fmt::format("{} {} {:.2f}", i ? "," : "", kCauses[i], double(since(s.closes[i])) * per);
  // Port 2211: what became of the other draws, by the first reason that holds.
  static constexpr const char *kTurns[] = {"views bound while it was not in use", "draws of their own kind", "that write memory or the stencil, or whose depth test has no direction",
                                           "without a depth write", "whose test fails at an equal depth", "that blend", "that kill pixels",
                                           "with a stencil test, a depth of their own or textures in the vertex shader", "that write no colour or leave one"};
  static_assert(std::size(kTurns) == plume::Deko3DPrePassStats::kTurns);
  std::string turned;
  for (uint32_t i = 0; i < plume::Deko3DPrePassStats::kTurns; ++i)
    if (const double n = double(since(s.turned[i])) * per; n > 0.0)
      turned += fmt::format("{} {:.1f} {}", turned.empty() ? "" : ",", n, kTurns[i]);
  RGPU_INFO("[renut] pre-pass (renut_pre_pass, A/B 1311; renut_pre_pass_least {}): in {} frames, each: {:.2f} groups with {:.1f} draws of {:.0f} that "
            "could be, their {:.0f} vertices and {:.0f} samples; {:.1f} not known yet, {:.1f} counted, {:.1f} chosen but not possible; not asked:{}; ended by{}{}{}",
            o.prePassLeast, frames, groups, draws, asked, vertices, samples, unknown, counted, refused, turned.empty() ? " none" : turned, ended,
            o.prePassCheck ? fmt::format("; the check: {} draws compared, {} differ", s.checked.load(std::memory_order_relaxed),
                                         s.differ.load(std::memory_order_relaxed))
                           : std::string(),
            o.ownWords && o.stateWords ? "" : "; it needs renut_stage_own_words and renut_stage_state_words");
}
#else
void Apply() {}
void FrameEnds() {}
bool HoldsKick() { return false; }
void Report() {}
#endif

}  // namespace renut::gpu::pre_pass
