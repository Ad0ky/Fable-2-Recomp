// Ports 2281 to 2283: see flat_frame.h.
#include "renut_engine/gpu/render/flat_frame.h"

#include <string>

#include "renut_engine/gpu/backend/lsfg_bare.h"
#include "renut_engine/gpu/guest/guest_memory.h"
#include "renut_engine/gpu/log.h"
#include "renut_engine/gpu/render/draw.h"
#include "renut_engine/gpu/render/surfaces.h"
#include "renut_engine/gpu/render/texture_layout.h"
#include "renut_engine/gpu/render/textures.h"

namespace renut::gpu::flat_frame {

uint8_t g_look = 0;

namespace {

using flat_picture::Verdict;

struct Frame {
  flat_picture::Finder finder;
  flat_picture::Places places;
  flat_cover::Cover cover;
  bool on = false;         // frames are generated: this one is looked at
  bool composite = false;  // the game's composite was drawn in it
  bool taken = false;      // the picture without the 2D was taken
  const char *why = nullptr;
};
Frame g_frame;

// renut_lsfg_keep_2d_check: what one frame's draws were taken for, in the order they came, like runs in one line.
struct Told {
  bool on = false;
  uint32_t frames = 0;
  std::string text, last;
  uint32_t times = 0;
  uint64_t target = 0;
  void End() {
    if (times > 1)
      text += '*' + std::to_string(times);
    times = 0;
    last.clear();
  }
  void Add(uint64_t key, const HostSurface *s, std::string what) {
    if (text.size() > 6000)
      return;
    if (key != target) {
      End();
      target = key;
      text += fmt::format(" | {:08X}{}:", key, s ? fmt::format(" {}x{}{}", s->width, s->height, s->samples != plume::RenderSampleCount::COUNT_1 ? " MSAA" : "") : "");
    }
    if (what != last) {
      End();
      last = what;
      text += ' ' + what;
    }
    ++times;
  }
};
Told g_told;

uint64_t KeyOf(const HostSurface &s) { return s.guest_va; }  // (one for an EDRAM view; the display-sized target of a frame has its scene's)

lsfg_bare::From FromOf(HostSurface &s) {
  lsfg_bare::From from;
  if (!s.texture || s.depth || s.samples != plume::RenderSampleCount::COUNT_1)
    return from;
  from.texture = s.texture.get();
  from.layout = &s.layout;
  from.slot = SurfaceSampleSlotLocked(&s);
  from.width = s.scale.Size(s.width);
  from.height = s.scale.Size(s.height);
  from.unorm8 = s.format == plume::RenderFormat::R8G8B8A8_UNORM || s.format == plume::RenderFormat::B8G8R8A8_UNORM;
  return from;
}
bool AlphaFits(const HostSurface &s) {
  return s.samples == plume::RenderSampleCount::COUNT_1 &&
         (s.format == plume::RenderFormat::R8G8B8A8_UNORM || s.format == plume::RenderFormat::B8G8R8A8_UNORM);
}

bool TakeLocked(HostSurface &s) {
  Frame &f = g_frame;
  const lsfg_bare::From from = FromOf(s);
  f.why = s.samples != plume::RenderSampleCount::COUNT_1 ? "the 2D is drawn into a multisampled target" : nullptr;
  if (f.why || !lsfg_bare::TakeLocked(from, f.why)) {
    f.taken = false;
    f.cover.Drop();
    g_look &= ~kLookCover;
    return false;
  }
  f.taken = true;
  if (lsfg_bare::SeenWantedLocked()) {
    f.cover.Begin(KeyOf(s), AlphaFits(s));
    g_look |= kLookCover;
  } else {
    f.cover.Drop();
    g_look &= ~kLookCover;
  }
  return true;
}

}  // namespace

bool TakesLocked() { return g_frame.on; }
uint64_t PageOf(uint32_t texture_va, const d3d::TextureFetchConstant *format) {
  if (!format) {
    const auto *const header = texture_va ? GuestPtr<const d3d::BaseTexture>(texture_va) : nullptr;
    if (!header)
      return 0;
    format = &header->Format;
  }
  return TextureFetch::HeaderAddressWord(format->dword[1]) >> 12;
}
bool CoverBegan() { return g_frame.cover.Began(); }
const flat_picture::Note *TextureLocked(uint64_t page) { return g_frame.finder.Texture(page); }
bool OfThisFrame(const flat_picture::Note &note) { return note.frame == g_frame.finder.frame(); }

void SceneWaitsLocked() {
  if (g_frame.on)
    g_look |= kLookStrips;
}

bool SceneDoneLocked(HostSurface *target) {
  g_look &= ~kLookStrips;
  Frame &f = g_frame;
  // Once a frame: a game may draw its last copy with the composite's shader too (Beautiful Katamari), and the HUD is in that one.
  if (!f.on || !target || f.composite)
    return false;
  if (HostSurface *const ui = UiTargetOfFrameLocked())  // (the scene was scaled into it: the rest of the frame goes there)
    target = ui;
  f.composite = true;
  return TakeLocked(*target);
}

bool SceneGoesOnLocked(const HostSurface &target) {
  const bool goes_on = g_frame.finder.GoesOn(KeyOf(target));
  if (g_told.on && goes_on) [[unlikely]]
    g_told.Add(KeyOf(target), &target, "scene");
  return goes_on;
}

void PassedOverLocked(const char *why) {
  if (g_told.on) [[unlikely]]
    g_told.Add(g_told.target, nullptr, why);
}

Act DrawLocked(const Draw &draw) {
  Frame &f = g_frame;
  HostSurface &target = *draw.target;
  const uint64_t key = KeyOf(target);
  Act act;
  if (draw.samples_cover)
    f.cover.Sampled();
  if ((g_look & kLookDraws) && draw.colour) {
    const auto drawn = f.finder.Draw(key, flat_picture::KindOf(draw.look), draw.look.pass, draw.own_view, draw.under, draw.copy);
    if (g_told.on) [[unlikely]] {
      static constexpr const char *kKinds[] = {"flat", "unsure", "scene"};
      g_told.Add(key, &target, fmt::format("{}{}{}{}{}{}", kKinds[size_t(flat_picture::KindOf(draw.look))], draw.look.pass ? draw.copy ? "(copy" : "(pass" : "",
                                           draw.look.pass ? fmt::format(" of {})", !draw.under ? "?" : draw.under->scene ? "scene" : "2D") : "",
                                           !draw.look.known ? "(w?)" : draw.look.screen_space ? "(pixels)" : "", draw.own_view ? "(own view)" : "",
                                           drawn.take ? "(TAKEN HERE)" : drawn.turned ? "(turn)" : drawn.goes_on ? "(goes on)" : ""));
    }
    if (drawn.take && !f.composite) {  // (behind a composite the picture is taken there)
      act.passed = true;
      if (TakeLocked(target))
        f.finder.Taken();
    }
  }
  if (f.cover.Began()) {
    const bool copies = draw.copy && draw.look.pass && draw.under && OfThisFrame(*draw.under) && draw.under->cover;
    const auto cover = f.cover.Draw(key, draw.blend, copies, AlphaFits(target));
    act.clear = cover.clear, act.on = cover.on;
  }
  return act;
}

void ClearedLocked(const HostSurface *colour, bool whole, bool depth) {
  Frame &f = g_frame;
  if (depth)
    f.finder.DepthCleared();
  if (g_told.on) [[unlikely]]
    g_told.Add(colour ? KeyOf(*colour) : g_told.target, colour, fmt::format("CLEAR({}{}{})", colour ? "colour" : "", colour && !whole ? " in part" : "", depth ? " depth" : ""));
  if (!colour)
    return;
  f.cover.Cleared(KeyOf(*colour));
  if (whole)
    f.finder.Cleared(KeyOf(*colour));
}

bool ResolvedLocked(HostSurface *from, uint64_t page, bool whole, bool in_place) {
  Frame &f = g_frame;
  const uint64_t key = KeyOf(*from);
  bool passed = false;
  const flat_cover::Cover::Copy copy = f.cover.Copied(key);
  if (copy.keep) {
    passed = whole && in_place && lsfg_bare::SeenLocked(FromOf(*from));
    if (!passed)
      f.cover.Failed();
  }
  f.finder.Copied(key, page, whole);
  if (g_told.on) [[unlikely]]
    g_told.Add(key, from, fmt::format("RESOLVE({:X}{})", page, whole ? "" : " in part"));
  if (flat_picture::Note *const note = f.finder.Texture(page)) {
    note->cover = copy.cover;
    if (!(g_look & kLookDraws))
      note->scene = true;  // (nobody looked at what is in it)
  }
  return passed;
}

void CarriedLocked(const HostSurface *from, const HostSurface *to) {
  if (g_frame.on && from && to)
    g_frame.finder.Carried(KeyOf(*from), KeyOf(*to));
}

bool Idle() {
  return !g_frame.on && !lsfg_bare::WantedLocked();
}

void ShownLocked(uint64_t page) {
  Frame &f = g_frame;
  if (f.on) {
    const bool looked = f.places.notes;
    const flat_picture::Note *const note = f.finder.Texture(page);
    const uint32_t cover = note && OfThisFrame(*note) ? note->cover : 0;
    const Verdict by_draws = looked ? f.finder.Show(page) : Verdict::kUnknown;
    if (!looked)
      f.finder.NextFrame();
    lsfg_bare::Shown shown;
    shown.verdict = f.places.Next(f.composite, by_draws);
    if (f.composite && !f.taken)
      shown.verdict = Verdict::kWhole;
    if (shown.verdict == Verdict::kBare) {
      shown.seen = f.cover.Show(cover);
      if (!shown.seen)
        shown.why = lsfg_bare::SeenWantedLocked() ? flat_cover::Name(f.cover.why()) : "renut_lsfg_keep_2d_seen_through is off";
    } else {
      f.cover.Drop();
      if (shown.verdict == Verdict::kWhole)
        shown.why = f.why ? f.why : note && note->parts ? "the picture is put together from parts" : "where its 2D begins was not known";
      else if (shown.verdict == Verdict::kNo2d)
        shown.seen = lsfg_bare::SeenWantedLocked();
    }
    lsfg_bare::ShownLocked(shown);
    if (g_told.on) [[unlikely]] {
      g_told.End();
      RGPU_INFO("[lsfg 2D draws] {:X} is shown: {}. The place wanted: turn {} of {:08X}.{}", page, flat_picture::Name(shown.verdict), f.finder.wanted().number,
                f.finder.wanted().target, g_told.text);
    }
  }
  g_told.on = false;
  if (f.on && lsfg_bare::Checking() && ++g_told.frames % 300 == 0) [[unlikely]]
    g_told.on = true, g_told.text.clear(), g_told.target = 0;
  const bool on = lsfg_bare::WantedLocked();
  if (on != f.on || (f.places.notes && f.places.composites == 0 && !(g_look & kLookDraws))) {
    // From here on (again) draws are looked at: what was noted of textures and targets before is not to be believed.
    f.finder = {};
    f.cover = {};
    if (on != f.on)
      f.places = {};
  }
  if (on && !f.on)
    lsfg_bare::ShownLocked({.verdict = Verdict::kUnknown});
  f.on = on;
  f.composite = f.taken = false;
  f.why = nullptr;
  g_look = on && f.places.notes ? kLookDraws : 0;
}

}  // namespace renut::gpu::flat_frame
namespace renut::gpu {
void FlatShownLocked(u32 front_buffer) {
  if (!flat_frame::Idle())
    flat_frame::ShownLocked(flat_frame::PageOf(front_buffer));
}
}  // namespace renut::gpu
