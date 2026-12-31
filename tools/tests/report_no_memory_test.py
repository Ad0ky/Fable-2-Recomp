# Port 2455 (sdk/src/ui/switch_perf.cpp, Report): a profiler report that finds no memory ends as a report left out, not as the game's end.
#   python tools/tests/report_no_memory_test.py
# Report's text from the source, around a made-up WriteReport that throws at every one of its steps in turn.
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CLANG = os.environ.get('CLANGXX', 'clang++')
source = open(os.path.join(ROOT, 'sdk/src/ui/switch_perf.cpp'), encoding='utf-8', newline='').read().replace('\r\n', '\n')
start = source.index('void Report(u64 elapsed_ticks')
body = source[start:source.index('\n}\n', start) + 3]
write = source[source.index('void WriteReport('):start]
if write.count('fclose(f);\n  f = nullptr;\n}') != 1 or 'FILE*& f' not in write or 'FILE* f' in write:
    sys.exit('report_no_memory_test: WriteReport no longer says whether its file is open')
MAIN = r'''
#include <cstdint>
#include <cstdio>
#include <new>
#include <vector>
using u64 = uint64_t;
constexpr unsigned kCounterCount = 2;
static unsigned g_sample_count = 0;
static int g_step = 0, g_open = 0;
static void Step(int at) { if (g_step == at) throw std::bad_alloc(); }
static FILE *Open() { ++g_open; return std::fopen("report.txt", "a"); }
static int Close(FILE *f) { --g_open; return std::fclose(f); }
void WriteReport(u64, u64, u64 *, const char *, FILE *&f) {
  Step(1); f = Open(); std::fputs("begun\n", f); Step(2); std::vector<int> v(4); Step(3); g_sample_count = 0; Close(f); f = nullptr;
}
''' + body.replace('std::fclose(f)', 'Close(f)') + r'''
int main() {
  int bad = 0;
  u64 counters[2] = {};
  for (int round = 0; round < 3; ++round)
    for (g_step = 0; g_step < 5; ++g_step) {
      g_sample_count = 7;
      Report(1, 1, counters, "x");
      if (g_open || g_sample_count) ++bad, std::printf("step %d: %d files open, %u samples left\n", g_step, g_open, g_sample_count);
    }
  FILE *f = std::fopen("report.txt", "r");
  char line[128];
  int begun = 0, left = 0;
  while (f && std::fgets(line, sizeof(line), f)) begun += line[0] == 'b', left += line[0] == '[';
  if (begun != 12 || left != 6) ++bad, std::printf("%d reports begun, %d said to be left out\n", begun, left);
  return bad != 0;
}
'''

def run(text):
    with tempfile.TemporaryDirectory() as d:
        open(os.path.join(d, 'a.cpp'), 'w', encoding='utf-8').write(text)
        exe = os.path.join(d, 'a.exe')
        subprocess.run([CLANG, '-std=c++20', '-static', os.path.join(d, 'a.cpp'), '-o', exe], check=True)
        return subprocess.run([exe], cwd=d, capture_output=True, text=True)


r = run(MAIN)
print(r.stdout.strip())
if r.returncode:
    sys.exit('report_no_memory_test: FAILED')
for a, b in (('      Close(f);\n', ''), ('    g_sample_count = 0;\n    static', '    static'), ('catch (const std::bad_alloc&)', 'catch (const int&)'),
             ('    if (f) {', '    if (!f) {')):
    assert MAIN.count(a) == 1, a
    if not run(MAIN.replace(a, b)).returncode:
        sys.exit('report_no_memory_test: planted mistake not found: ' + a)
print('report_no_memory_test: ok, 4 planted mistakes found')
