#pragma once
// banjo-nx (2026-12-29, banjo_renut_record_kept_bindings, A/B 4257): the last binds of the vertex shaders a recording device drew with,
// beside the device's other recording state. A recorded draw asked the renderer's table each time (128 KB, a shader an entry anywhere in
// it: LastBindingOf, 0.77 ms a frame of the job threads in Showdown Town, seven tenths of it waiting for that one load).
#include <atomic>
#include <cstdint>

namespace renut::gpu::kept_bindings {

struct Kept {
  static constexpr uint32_t kEntries = 64;
  uint32_t generation = 0;
  struct {
    uint32_t shader = 0, id = 0;
  } at[kEntries];
};

// 'generation': raised after every change of any shader's last bind (read before 'look', so a change during the look shows at the next
// draw). look(shader): the table's answer. 'looks' counts them.
template <class Look>
[[gnu::always_inline]] inline uint32_t Id(Kept &kept, uint32_t shader, const std::atomic<uint32_t> &generation, uint64_t &looks, Look &&look) {
  const uint32_t now = generation.load(std::memory_order_relaxed);
  if (now != kept.generation) [[unlikely]] {
    kept = {};
    kept.generation = now;
  }
  auto &entry = kept.at[(shader * 2654435761u) >> 26];
  if (entry.shader != shader) [[unlikely]] {
    std::atomic_thread_fence(std::memory_order_acquire);  // (the look sees what the generation stands for)
    entry.id = look(shader);
    entry.shader = shader;
    ++looks;
  }
  return entry.id;
}
static_assert(Kept::kEntries == 1u << (32 - 26));

} // namespace renut::gpu::kept_bindings
