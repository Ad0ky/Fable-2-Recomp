// banjo-nx (2026-12-30): a draw's spec answers and its pipeline by their name (banjo_renut_named_answers, A/B 4311). Included by draw.cpp behind SpecByCodes.
//
// A frame asks for the same answers in the same order as the one before (spec_order.h), so the next draw's were known already; what cost was the
// proof that they are its own: Showdown Town by day 3,300 times a frame a call of some 200 instructions, the targets' words, each texture's code, the
// scalars. All of that but the two shaders is the same from draw to draw: it changes some 150 times a frame. So it has a number (SpecState::number), the same
// for the same contents in every frame (state_numbers.h), and a place in the order says in which state its answers were compared and held:
// there they are the draw's if its shaders are theirs, nobody has made others over them, and its fetches have the byte order that nearly all have.
//
// What can move another answer under a draw, and what tells: another variant or record of a shader has another cache entry (compared); a slot's
// type, sampler or size, a scalar, a target's format, the colour mask, the A/B half are in the state; answers made over have another number.
// A pass with other targets has other formats or another mask, or the answers are the same. The pipeline's entry is only guessed by the name and compared
// whole as before, so a variant built in the background, or a pipeline released, needs no word here.
REXCVAR_DEFINE_BOOL(banjo_renut_named_answers, true, "Banjo/Enhancements",
                    "Renut's renderer (banjo-nx, 2026-12-30): a draw's kept answers for the shaders' constants and its pipeline are taken from where the "
                    "last frame had them; that the answers hold is one number compared, not the words they were made of (needs "
                    "renut_spec_by_codes and renut_spec_order). The same draws. In-run A/B 4311. false: compared word by word, the pipeline by its key, as "
                    "before")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(banjo_renut_named_answers_verify, false, "Banjo/Enhancements",
                    "banjo_renut_named_answers: the answers taken by their name are also compared word by word, a difference counted and logged. "
                    "Diagnostics, slow")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

// Word for word what the state's number stands for.
struct SpecStateWords {
  u32 codes[32];
  u32 scalars[kSpecScalars];
  u32 mask, count, ab, info[4], dims[2];
  u32 none[3];
};
static_assert(sizeof(SpecStateWords) == 256);
StateNumbers<sizeof(SpecStateWords) / 4, SpecOrder::kStates> g_spec_states;
struct SpecNamesCounts {
  u32 looked = 0, states = 0, renewed = 0, others = 0, proven = 0, verified = 0, differ = 0;
} g_spec_names;  // the 10 s line's

u32 g_spec_state_by_words = 0;  // the state's slots whose codes do not say all
static_assert(offsetof(SharedMarks, scalars_seen) == offsetof(SharedMarks, held_fetch_slots_zero) + 1 &&
              offsetof(SharedMarks, scalars_no) == offsetof(SharedMarks, held_fetch_slots_zero) + 2);
// The scalars' number, and in its lowest bits whether it is an older one's (SharedMarks::scalars_seen): one word to compare.
[[gnu::always_inline]] inline u32 SpecScalarsWord() {
  u32 w;
  std::memcpy(&w, reinterpret_cast<const u8 *>(&g_shared_marks) + offsetof(SharedMarks, held_fetch_slots_zero), 4);
  return w >> 8;
}

// Once a frame (AdvanceStreamCacheFrameLocked; port 2218) and once a replay. A frame's number that is one behind costs the frame's first ask a look
// (SpecNamedOther), no more.
void SpecNamesTurn() {
  static std::atomic<int8_t> slot{0}, verify{0};
  SpecState &st = g_spec_state;
  st.on = ::rex::LatchedFlag(slot, [] { return bool(REXCVAR_GET(banjo_renut_named_answers)); }) && banjo::renut_gpu::g_ab_off_plain != 4311 &&
          SpecByCodesOn() && SpecOrderOn();
  if (!st.on)
    return;
  st.on += ::rex::LatchedFlag(verify, [] { return bool(REXCVAR_GET(banjo_renut_named_answers_verify)); });
  st.keeps = g_spec_codes->keeps - 1;
  st.frame = u32(TextureFrameLocked());
  g_spec_order.Guess(uint16_t(st.frame));
}
// Every fetch by address has the byte order that this game gives all its buffers (8 in 32): the only one that a name stands for.
[[gnu::always_inline]] inline bool SpecOrdersUsual(const SharedConstants &sc, u32 memory_fetches) {
  const u32 *const slots = &sc.vertex_fetch_slots[64];
  u32 other = 0;
  for (u32 bits = memory_fetches; bits; bits &= bits - 1)
    other |= slots[std::countr_zero(bits)] ^ 2u;
  return (other & 3u) == 0;
}
// Whether 'name' says that its answers are the ones of this draw's shaders in 'state' (the state of now, not 0). (The comparisons in one chain, '&':
// each is a load and one instruction, and the answer is nearly always yes.)
[[gnu::always_inline]] inline bool SpecNameHolds(SpecOrder::Name name, const SpecKeep &k, const SpecAsk &a, const SharedConstants &sc, u32 memory_fetches) {
  return (k.vs_entry == a.vs_entry) & (k.ps_entry == a.ps_entry) & (SpecOrder::MadeOf(k.answers_gen) == SpecOrder::Made(name)) &&
         SpecOrdersUsual(sc, memory_fetches);
}
// The answers at the next place, if they are the draw's.
[[gnu::always_inline]] inline SpecKeep *SpecNamedNext(SpecState &st, const SpecAsk &a, const SharedConstants &sc, u32 memory_fetches) {
  const SpecOrder::Name name = g_spec_order.Next();
  if (SpecOrder::State(name) != st.number) [[unlikely]]
    return nullptr;
  SpecKeep &k = st.keeps[SpecOrder::AtFrom1(name)];
  if (!SpecNameHolds(name, k, a, sc, memory_fetches)) [[unlikely]]
    return nullptr;
  SpecOrderAhead(st.keeps, g_spec_order.Right(name));
  k.used_frame = uint16_t(st.frame);
  g_spec_lines_seen = 0;
  return &k;
}
// Whether the state is the one of g_spec_state, but for the slots' codes, which say it themselves (SpecSlotCodes). The scalars' lines written since
// their number was taken: the caller's.
[[gnu::always_inline]] inline bool SpecStateStands(const SpecState &st, const SpecAsk &a) {
  if (!((st.dims == a.dims) & (st.scalars == SpecScalarsWord()) & (st.mask == a.mask) & (st.count == a.targets->color_count) & (st.ab == a.ab)))
    return false;
  for (u32 i = 0; i < a.colors; ++i)
    if (st.info[i] != (a.targets->colors[i] ? a.targets->colors[i]->color_info_word : 0u))
      return false;
  return true;
}
[[gnu::always_inline]] inline bool SpecScalarLinesWritten(bool pushed) {  // ('pushed': the block's lines, so that all are in spec_seen)
  const SharedMarks &m = g_shared_marks;
  return ((m.spec_seen | (pushed ? 0u : m.dirty & ~m.spec_exempt)) & kSpecScalarLines) != 0;
}
// The state of now into g_spec_state.
[[gnu::noinline]] void SpecStateRenew(const SpecAsk &a, const SharedConstants &sc) {
  SpecState &st = g_spec_state;
  if (g_slot_codes_moved || g_slot_codes_dims != a.dims)
    SpecSlotCodes(sc, a.dims);
  if (g_shared_marks.scalars_seen || SpecScalarLinesWritten(false)) {  // (as SpecByCodes asks it)
    u32 now[kSpecScalars];
    SpecScalarsOf(sc, now);
    SpecScalarsNumber(now);
  }
  if (st.number && SpecStateStands(st, a))
    return;
  ++g_spec_names.states;
  SpecStateWords w{};
  std::memcpy(w.codes, g_slot_code, sizeof(w.codes));
  std::memcpy(w.scalars, g_spec_scalars.words[g_spec_scalars.last], sizeof(w.scalars));
  w.mask = st.mask = a.mask;
  w.count = st.count = a.targets->color_count;
  w.ab = u32(st.ab = a.ab);
  for (u32 i = 0; i < 4; ++i)
    w.info[i] = st.info[i] = i < a.colors && a.targets->colors[i] ? a.targets->colors[i]->color_info_word : 0u;
  std::memcpy(w.dims, &a.dims, sizeof(w.dims));
  st.dims = a.dims;
  st.scalars = SpecScalarsWord();
  g_spec_state_by_words = 0;
  for (u32 r = 0; r < 32; ++r)
    g_spec_state_by_words |= u32((w.codes[r] & spec_codes::kByWords) != 0) << r;
  u32 words[sizeof(w) / 4];
  std::memcpy(words, &w, sizeof(w));
  bool again = false;
  st.number = g_spec_states.Of(words, uint16_t(st.frame), again);
  if (again) [[unlikely]]
    g_spec_order.ForgetStates();
}
[[gnu::cold, gnu::noinline]] void SpecNamedVerify(const SpecKeep &k, const SpecAsk &a, const SharedConstants &sc, u32 fetches) {
  SpecNamesCounts &n = g_spec_names;
  ++n.verified;
  if (!(SpecCodesHold(k, a, sc, fetches) && SpecInputsSame(k, sc)) && n.differ++ < 8)
    RGPU_WARN("banjo_renut_named_answers: answers named for a draw that are not its own (VS {:016X}, PS {:016X})", a.vs_entry ? a.vs_entry->hash : 0,
              a.ps_entry ? a.ps_entry->hash : 0);
}
// The name does not say it, or not in the state that was: the state of now, then SpecByCodes as before, and what it found into the name.
[[gnu::noinline]] SpecKeep *SpecNamedOther(SpecAsk a, const SharedConstants &sc, u32 fetches, u32 memory_fetches, bool &found) {
  SpecState &st = g_spec_state;
  SpecNamesCounts &n = g_spec_names;
  ++n.looked;
  st.frame = u32(TextureFrameLocked());
  g_spec_order.Guess(uint16_t(st.frame));
  const bool usual = !a.bound && !a.per_instance;  // (the bound fetches' words are in no state)
  if (usual) {
    SpecStateRenew(a, sc);
    if (st.on == 2) [[unlikely]] {  // (SpecByCodes answers)
      const SpecOrder::Name name = g_spec_order.Next();
      if (SpecOrder::State(name) == st.number && SpecNameHolds(name, st.keeps[SpecOrder::AtFrom1(name)], a, sc, memory_fetches))
        SpecNamedVerify(st.keeps[SpecOrder::AtFrom1(name)], a, sc, fetches);
    } else if (SpecKeep *const k = SpecNamedNext(st, a, sc, memory_fetches)) {
      ++n.renewed;
      found = true;
      return k;
    }
  }
  SpecKeep *const k = SpecByCodes(a, sc, fetches, found);
  // (Answers that are made now get their number behind this: the next frame's draw says it.)
  if (found && usual && !(fetches & g_spec_state_by_words) && SpecOrdersUsual(sc, memory_fetches)) {
    ++n.proven;
    g_spec_order.Holds(u32(k - g_spec_codes->keeps), st.number, SpecOrder::MadeOf(k->answers_gen));
  } else {
    ++n.others;
  }
  return k;
}
// SpecByCodes for a draw in order: its kept answers ('found'), or the place to make them in. 'memory_fetches': the vertex shader's; 'pushed': the block's
// written lines have just been pushed. 'ask' gives the SpecAsk: written to memory only where a function out of line takes it. (Whether the draw has bound
// fetches is its vertex shader's: no name of such a one has a state.)
template <class Ask>
[[gnu::always_inline]] inline SpecKeep *SpecNamed(const Ask &ask, const SharedConstants &sc, u32 fetches, u32 memory_fetches, bool pushed, bool &found) {
  SpecState &st = g_spec_state;
  if (st.on == 1) [[likely]] {
    const SpecAsk a = ask();
    if (st.number && !g_slot_codes_moved && !a.per_instance && !SpecScalarLinesWritten(pushed) && SpecStateStands(st, a)) [[likely]] {
      if (SpecKeep *const k = SpecNamedNext(st, a, sc, memory_fetches)) [[likely]] {
        ++st.named;
        found = true;
        return k;
      }
    }
  }
  bool other = false;
  SpecKeep *const k = st.on ? SpecNamedOther(ask(), sc, fetches, memory_fetches, other) : SpecByCodes(ask(), sc, fetches, other);
  found = other;
  return k;
}
std::string SpecNamesReport() {
  SpecNamesCounts &n = g_spec_names;
  const u32 named = std::exchange(g_spec_state.named, 0u);
  if (!named && !n.looked)
    return {};
  std::string out = fmt::format("; spec answers by their name (banjo_renut_named_answers, A/B 4311): {} draws at once, {} behind a look at the state ({} "
                                "states, {} contents so far), {} compared and named, {} that no name stands for; verify: {} looked at, {} differ",
                                named, n.renewed, n.states, g_spec_states.Made(), n.proven, n.others, n.verified, n.differ);
  n = {.differ = n.differ};
  return out;
}
