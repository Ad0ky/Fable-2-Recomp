# Port 2284 (renut_lsfg_commands_wait): LSFG's present thread writes a job's list over that of the job two before only when the GPU has read it.
# First a model of the thread, the queue and the display with random times: without the wait lists are written over that are still to be read (one
# picture a job, the GPU behind), with it none. Then the real code: the wait stands where the model has it. Planted mistakes are seen.
#   python tools/tests/lsfg_commands_wait_test.py
import os, random, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def read(*path):
    with open(os.path.join(ROOT, *path), encoding='utf-8') as f:
        return f.read().replace('\r\n', '\n')


def model(waits, seed, gens=0, images=3, jobs=400, early=0.05):
    """How many lists were written while the GPU had still to read what they are written over. A job: (gens + 1) images, one piece of memory of two.
    As a rule an image is free again when the one after it is on the display, and that holds the thread back enough. 'early', the model's assumption for
    what was seen on the console: the display gives it back before, and the thread is a job further ahead. The game's frame comes late at times."""
    rnd = random.Random(seed)
    thread = gpu = 0.0  # when each is free
    shown, done, over = [], [0.0, 0.0], 0  # the images' times on the display; when the GPU was done with a slot's last job
    for n in range(jobs):
        k = n % 2
        game = thread + (rnd.uniform(20, 60) if rnd.random() < 0.05 else rnd.uniform(0, 6))  # the game's frame is ready on the GPU
        for g in range(gens + 1):
            if len(shown) >= images:
                thread = max(thread, shown[-images if rnd.random() < early else 1 - images])
            if g == 0 and n >= 2:
                if waits:
                    thread = max(thread, done[k])
                over += done[k] > thread
            thread += 0.2
            gpu = max(gpu, thread, game) + 1.5
            shown.append(max(gpu, shown[-1] if shown else 0.0))
        done[k] = gpu
        thread += 0.3
    return over


def checks(lsfg, header, commands):
    worker = lsfg[lsfg.index('void PresentWorker() {'):lsfg.index('void EnsurePresentThread(')]
    show = worker[worker.index('const auto show = '):]
    order = ['if (dkQueueIsInErrorState(st.present_queue)) [[unlikely]]', 'plume::Deko3DReportQueue(st.present_queue, ', 'dkQueueAcquireImage(',
             'if (std::exchange(list_waits, false))\n        CommandsRead(st, k);', 'dkCmdBuf']
    at = [show.find(s) for s in order]
    yield 'the wait stands between the image and the first command, the report before the image', -1 not in at and at == sorted(at)
    head = worker[:worker.index('const auto show = ')]
    yield 'a slot that has had a job is asked, and only once a job', 'bool list_waits = st.done_used[k];' in head and worker.count('list_waits') == 2
    yield 'no command is written before it', not re.search(r'dkCmdBuf(?!AddMemory)\w*\(st\.present_cmd', head)
    yield 'the slot\'s fence is given behind the job\'s last command', worker.index('dkQueueSignalFence(st.present_queue, &st.done[k], false);') > worker.rindex('show(')
    wait = lsfg[lsfg.index('void CommandsRead('):]
    wait = wait[:wait.index('\n}\n')]
    yield 'the slot\'s own fence', wait.count('dkFenceWait(&st.done[k], ') == 2
    yield 'a queue in error ends the wait', '!dkQueueIsInErrorState(st.present_queue)' in wait
    yield 'the key: on', re.search(r'REXCVAR_DEFINE_BOOL\(renut_lsfg_commands_wait, true,', lsfg) is not None and 'while (waits && ' in wait
    yield 'the report asks the queue it is given', 'void Deko3DReportQueue(DkQueue queue, const char *where);' in header and \
        re.search(r'void Deko3DReportQueue\([^{]*\{[^}]*dkQueueIsInErrorState\(queue\)\)\s*reportChannel\([^;]*\(queue\) \+ 0x18\)', commands) is not None


MISTAKES = [
    (0, 'if (std::exchange(list_waits, false))\n        CommandsRead(st, k);\n      dkCmdBufBarrier(st.present_cmd, DkBarrier_Full, DkInvalidateFlags_Image);',
     'dkCmdBufBarrier(st.present_cmd, DkBarrier_Full, DkInvalidateFlags_Image);\n      if (std::exchange(list_waits, false))\n        CommandsRead(st, k);'),
    (0, 'bool list_waits = st.done_used[k];', 'bool list_waits = st.done_used[k ^ 1];'), (0, 'dkFenceWait(&st.done[k], 2', 'dkFenceWait(&st.done[k ^ 1], 2'),
    (0, 'renut_lsfg_commands_wait, true', 'renut_lsfg_commands_wait, false'), (0, ' && !dkQueueIsInErrorState(st.present_queue)) {', ') {'),
    (0, 'plume::Deko3DReportQueue(st.present_queue, ', '(void)('), (2, '(queue) + 0x18', '(device->queue) + 0x18'),
]


def main():
    bad = []
    without = sum(model(False, s) for s in range(20))
    if sum(model(False, s, early=0.0) for s in range(20)) > 20:  # (the third job at most, when all three images are free)
        bad.append('model: the images hold the thread back when none comes back early')
    with_it = sum(model(True, s, g) for s in range(20) for g in (0, 1, 3))
    if not without or with_it:
        bad.append('model')
    texts = [read('app', 'src', 'renut_engine', 'gpu', 'backend', 'lsfg_present.cpp'), read('app', 'thirdparty', 'plume', 'plume_deko3d.h'),
             read('app', 'thirdparty', 'plume', 'plume_deko3d_commands.cpp')]
    bad += [name for name, ok in checks(*texts) if not ok]
    for i, old, new in MISTAKES:
        planted = list(texts)
        planted[i] = texts[i].replace(old, new, 1)
        if planted[i] == texts[i]:
            bad.append('no place for a planted mistake: ' + old)
        elif all(ok for _, ok in checks(*planted)):
            bad.append('not seen: ' + new)
    for b in bad:
        print('WRONG:', b)
    print('lsfg_commands_wait_test:', 'WRONG' if bad else 'ok', '(the model: %d of 8000 lists written over unread ones without the wait, %d of 24000 with it; %d planted mistakes seen)'
          % (without, with_it, len(MISTAKES)))
    return 1 if bad else 0


sys.exit(main())
