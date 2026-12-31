#pragma once
// Port 1222 (fh1-nx, KazekiKitten, 2026-12-26): what NetDll_select takes from a guest set. A set of more than 64 wrote past
// the host's 64 places (only an assert stood there, and the shipped build has none), and a handle that is no socket cut the
// set short without a word: the sockets behind it were never waited for. The console answers WSAENOTSOCK then.
#include <cstdint>

namespace rex::kernel::xam {

constexpr uint32_t kSelectSetMost = 64;          // the console's FD_SETSIZE: fd_array's size
constexpr uint32_t kSelectNoSocket = 0xFFFFFFFF;  // INVALID_SOCKET ends the set, as before

// handle_at(i): the guest's i-th handle; take(place, handle): puts that socket into the host's place, false if it is none.
// Returns how many were taken, -1 when one of them is no socket.
template <class HandleAt, class Take>
int LoadSelectSet(uint32_t guest_count, HandleAt&& handle_at, Take&& take) {
  const uint32_t count = guest_count < kSelectSetMost ? guest_count : kSelectSetMost;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t handle = handle_at(i);
    if (handle == kSelectNoSocket) return int(i);
    if (!take(i, handle)) return -1;
  }
  return int(count);
}

// Port 2074 (tf2rotf-nx, mzy1996, 2026-12-28; the fix 24 of its Transformers3DOTM-NX): a select with no socket in any of its
// sets. Winsock, whose rules XNet follows and which the PC build asks, answers WSAEINVAL at once. The Switch's sleeps: with no
// time given for ever, a thread of the game that never comes back.
constexpr uint32_t kWsaEInval = 10022;
constexpr bool SelectOfNothing(uint32_t readable, uint32_t writable, uint32_t failed) {
  return (readable | writable | failed) == 0;
}

// Port 2313 (DI-nx, ramonDias07, 2026-12-30; net_select_empty_wait): how long such a select sleeps before its answer, in
// microseconds: the time the game gave, 100 ms at most; none for ever or for a time below 0.
constexpr uint32_t SelectOfNothingNap(bool timed, int32_t seconds, int32_t microseconds) {
  constexpr int64_t kMost = 100'000;
  const int64_t asked = timed ? int64_t(seconds) * 1'000'000 + microseconds : 0;
  return uint32_t(asked < 0 ? 0 : asked < kMost ? asked : kMost);
}

// Port 2440 (farcry3-nx, markaurel13, 2026-11-24): a select whose sockets have no descriptor of the host (offline ones), with a
// time given: nothing can come in, so it is that time's sleep and 0, as on a console without a network. Asked of the Switch's
// service it took one of its few sessions for nothing, and that port saw it stand still there even with a time of 0.
// Microseconds to sleep; -1: the host is asked (a socket of the host's, or no time given: it waits, as the console does).
constexpr int64_t SelectOnlySleeps(int host_descriptors, bool timed, int64_t seconds, int64_t microseconds) {
  if (host_descriptors > 0 || !timed || seconds < 0 || microseconds < 0) return -1;
  return seconds * 1000000 + microseconds;
}

}  // namespace rex::kernel::xam
