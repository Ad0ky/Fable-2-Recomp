// banjo-nx (2026-12-30, banjo_gpu7_index_ranges / A/B 4454; part of render/draw.cpp, as view_cull.inl is): a draw that the view or a shadow map sees a part of takes only
// the parts of its index list that may be seen. index_ranges.h says why every pixel is the same.
//
// - When a box is made behind a draw (view_cull.inl Make), the thread that makes the depth twins' lists reads the mesh's memory once more and gives the box ranges: of
//   the twin's list if it gets one, else of the game's.
// - The recording thread that finds the box inside, or half inside, asks its ranges by the same rows (RecordedRanges) and leaves the pieces beside the draw's op (Cut).
// - The replay asks what it asks before it leaves a draw out: the box, its shader, its memory, the queries (InPart). EmitFastDraw then draws the pieces with the one
//   state of the draw. A draw that takes another way is drawn whole.
// - Never: strips, vertices on bones, more than one instance, the fur's shaders (as AskTwin), a shader that writes memory, a draw that a query counts.
// Off: Showdown Town on the console (r41_g9ab, 12 pairs) -0.03 +- 0.15 ms of the GPU, and 1.37 +- 0.27 ms more over all CPU threads (0.37 of the main thread),
// though 207,000 of the 283,900 indices of 73 draws a frame are left out: the vertex units have room there. The verify: 57,151 draws, 0 wrong.
REXCVAR_DEFINE_BOOL(banjo_gpu7_index_ranges, false, "Banjo/Enhancements",
                    "Renut's renderer (banjo-nx, 2026-12-30), with renut_view_cull and banjo_renut_view_cull_recorded: of a mesh that the view or a shadow map sees a part of, only the "
                    "parts of its index list are drawn that may be seen, in four pieces at the most: the vertex shader does not run for triangles that are clipped away whole. "
                    "The same picture. In-run A/B 4454 (all), 4455 (draws of many copies of a mesh), 4456 (draws that take a depth twin's list). false: each draw whole, as before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(banjo_gpu7_index_ranges_verify, false, "Banjo/Diagnostics",
                    "banjo_gpu7_index_ranges: one draw in four that is made in pieces reads its mesh again and puts every corner that is left out through the shader's rows with the constants "
                    "of the moment; a triangle that is not past one side of the view is logged and counted (none is the answer wanted). Costs the main thread")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
namespace range_cull {

using recorded_view::Cut;
enum Not : u32 { kNotBox, kNotRanges, kNotQuery, kNotShader, kNotMemory, kNotHalf, kNotList, kNotInstances, kNotFast, kNotCount };
struct State {
  index_ranges::Table *table = nullptr;  // never freed: the recording threads read it
  bool full = false;
  u32 sweep = 0;
  // The log's.
  uint64_t taken = 0, twins = 0, copies = 0, pieces = 0, indices = 0, left = 0, not_taken[kNotCount] = {}, made = 0, none = 0, no_room = 0, idle = 0, written = 0, compared = 0, differ = 0;
};
State g_state;
std::atomic<const index_ranges::Table *> g_table{nullptr};  // for the recording threads
const Cut *g_draw = nullptr;  // the pieces of the draw that is being made (InPart); null: whole

// Whether a draw is made in pieces in this half of an A/B run ('ab': its number).
inline bool KindOn(bool copies, bool twin, int ab) { return ab != 4454 && (ab != 4455 || !copies) && (ab != 4456 || !twin); }

void Keep(u32 slot, const std::vector<index_ranges::Range> &ranges, bool twin) {
  State &s = g_state;
  if (!s.table) {
    s.table = new index_ranges::Table;
    g_table.store(s.table, std::memory_order_release);
  }
  if (ranges.empty()) {
    s.table->Drop(slot);
    ++s.none;
  } else if (s.table->Keep(slot, ranges, twin)) {
    ++s.made;
  } else {
    s.full = true;
    ++s.no_room;
  }
}
void Drop(u32 slot) {
  if (State &s = g_state; s.table)
    s.table->Drop(slot);
}
// In EmitFastDraw, with the draw's index buffer known: its pieces, or null. 'twin': the twin's list has been taken; 'count': the indices of the list.
[[gnu::noinline]] const Cut *Take(bool twin, u32 count, u32 instances) {
  State &s = g_state;
  const Cut *const cut = std::exchange(g_draw, nullptr);
  if (cut->twin != twin || cut->count != count || instances != 1) [[unlikely]] {
    ++s.not_taken[instances != 1 ? kNotInstances : kNotList];
    return nullptr;
  }
  ++s.taken;
  s.twins += twin;
  s.copies += cut->copies;
  s.pieces += cut->pieces;
  s.indices += count;
  s.left += cut->left;
  return cut;
}

}  // namespace range_cull
