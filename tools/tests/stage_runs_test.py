#!/usr/bin/env python3
"""banjo-nx (2026-12-29, banjo_constants_where_recorded): a recording whose bytes the command stage reads stays as it is until the stage has played
the chunk that names them.

The program's own KeepForStage and DropPlayedRuns (guest/command_buffers.cpp) and its chunk queue (gpu/stage_queue.h), with a stage thread that reads
each named place late. Two game threads record buffers over and over by BeginRecording's rule (a buffer that something still holds is
replaced, another one cleared in place) and run them; one of the runs in five holds two buffers. Checked: every byte the stage reads is what the
run held when it was replayed; buffers are cleared in place most of the time; nothing is held at the end. Then the same without the hold, which must
fail (else the test would see nothing).
Exit code 0: all pass."""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
APP = os.path.join(HERE, '..', '..', 'app', 'src')
SOURCE = os.path.join(APP, 'renut_engine', 'gpu', 'guest', 'command_buffers.cpp')

TEST = r'''
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>
constexpr uint32_t kWords = 512, kChunks = 32;
struct Buffer { std::atomic<uint32_t> words[kWords]; };  // (atomic: the broken half races on purpose)
struct Run { std::vector<std::shared_ptr<Buffer>> buffers; uint32_t value; };
struct Named { const std::atomic<uint32_t> *at; uint32_t want; };
// The recorder: a chunk of named places, handed over when it is full enough; the stage plays them in order.
std::vector<Named> g_chunks[kChunks], g_now;
std::atomic<uint64_t> g_handed{0}, g_played{0};
std::atomic<bool> g_stop{false};
std::atomic<uint64_t> g_faults{0}, g_read{0};
namespace banjo::renut_gpu::record {
uint64_t StageMark() { return g_handed.load() + (g_now.empty() ? 0 : 1); }
bool StagePlayed(uint64_t mark) { return g_played.load(std::memory_order_acquire) >= mark; }
}
bool g_recording_named = false;
@HOLD@
void HandOver() {
  while (g_handed.load() - g_played.load() >= kChunks) std::this_thread::yield();
  g_chunks[g_handed.load() % kChunks] = std::exchange(g_now, {});
  g_handed.fetch_add(1);
}
void Stage() {
  for (uint32_t n = 1;; ++n) {
    while (g_played.load() == g_handed.load()) { if (g_stop) return; std::this_thread::yield(); }
    if (n % 7 == 0) std::this_thread::sleep_for(std::chrono::microseconds(200));  // late
    for (const Named &p : g_chunks[g_played.load() % kChunks]) { g_faults += p.at->load(std::memory_order_relaxed) != p.want; ++g_read; }
    g_played.fetch_add(1, std::memory_order_seq_cst);
  }
}
std::mutex g_turn, g_record;  // the renderer's turn; g_record_mutex
std::atomic<uint64_t> g_new{0}, g_again{0};
void Game(uint32_t who, bool hold) {
  std::shared_ptr<Buffer> slots[12];
  uint32_t value = who << 28;
  for (uint32_t frame = 0; frame < 800; ++frame) {
    for (uint32_t i = 0; i < 12; ++i) {
      auto &slot = slots[i];
      {  // BeginRecording
        std::lock_guard lock(g_record);
        if (slot && slot.use_count() > 1) DropPlayedRuns();
        if (!slot || slot.use_count() > 1) { slot = std::make_shared<Buffer>(); ++g_new; } else { ++g_again; }
      }
      ++value;
      for (auto &w : slot->words) w.store(value, std::memory_order_relaxed);
      auto run = std::make_shared<Run>();
      run->buffers.push_back(slot);
      if (i && i % 5 == 0) run->buffers.push_back(slots[i - 1]);
      run->value = value;
      std::lock_guard turn(g_turn);  // the replay
      if (i % 4 != 3) {  // (a run of clears alone names nothing)
        for (uint32_t b = 0; b < run->buffers.size(); ++b)
          for (uint32_t k = 0; k < kWords; k += 37) g_now.push_back({&run->buffers[b]->words[k], value - b});
        g_recording_named = true;
        if (g_now.size() > 60) HandOver();
      }
      if (hold) KeepForStage(std::move(run)); else g_recording_named = false;
    }
    if (frame % 16 == 0) std::this_thread::yield();
  }
  std::lock_guard turn(g_turn);
  if (!g_now.empty()) HandOver();
  while (g_played.load() != g_handed.load()) std::this_thread::yield();
}
int main() {
  bool bad = false;
  for (const bool hold : {true, false}) {
    g_faults = g_read = g_new = g_again = 0;
    g_stop = false;
    std::thread stage(Stage), a(Game, 1, hold), b(Game, 2, hold);
    a.join(); b.join();
    g_stop = true;
    stage.join();
    DropPlayedRuns();
    const size_t left = StageRuns().size();
    std::printf("%s: %llu words read late, %llu not what the run held; buffers cleared in place %llu times, replaced %llu; %zu held at the end\n",
                hold ? "held" : "not held (must fail)", (unsigned long long)g_read.load(), (unsigned long long)g_faults.load(), (unsigned long long)g_again.load(), (unsigned long long)g_new.load(), left);
    bad |= hold ? g_faults != 0 || left || g_again == 0 : g_faults == 0;
    // (a buffer let go too early would be freed in the second half: its slots keep it, so the words are read, only changed)
  }
  std::printf(bad ? "FAIL\n" : "ok\n");
  return bad;
}
'''


def main():
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++') or \
        next((p for p in (r'C:\devkitPro\msys2\clang64\bin\clang++.exe',) if os.path.exists(p)), None)
    if not cxx:
        print('SKIP: no host C++ compiler')
        return 0
    text = open(SOURCE, encoding='utf-8').read().replace('\r\n', '\n')
    i = text.index('struct StageRun {')
    hold = text[i:text.index('void QueueReplay(', i)]
    begin = text[text.index('void BeginRecording('):]
    assert begin.index('DropPlayedRuns()') < begin.index('if (!slot || slot.use_count() > 1) {'), 'BeginRecording lets the played runs go first'
    with tempfile.TemporaryDirectory() as d:
        src, exe = os.path.join(d, 't.cpp'), os.path.join(d, 't.exe')
        open(src, 'w', encoding='utf-8').write(TEST.replace('@HOLD@', hold))
        subprocess.run([cxx, '-std=c++20', '-O2', '-Wall', '-o', exe, src] + (['-static'] if os.name == 'nt' else ['-pthread']), check=True)
        p = subprocess.run([exe], capture_output=True, text=True, timeout=200)
        print(p.stdout.strip() or 'FAIL: exit %d' % p.returncode)
        return p.returncode != 0


if __name__ == '__main__':
    sys.exit(main())
