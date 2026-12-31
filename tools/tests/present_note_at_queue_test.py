"""Port 2366: display_sync's note of an image that the command stage presents is the stage's, after the present, with the image's own fence.

The model runs the two threads (the drawing thread hands presents to the stage, at most one behind; the stage presents, counts the fence, notes)
in every order, with the display thread's rule beside them: an image is on the display at the first refresh at which the fence of its number has
been signalled. The order of the calls is read from the source; the planted mistakes are the source's text changed.
"""
import os
import re
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def read(*p):
    with open(os.path.join(ROOT, 'app', 'src', 'renut_engine', *p), encoding='utf-8', newline='') as f:
        return f.read().replace('\r\n', '\n')


PRESENT, DEVICE, SYNC = read('gpu', 'backend', 'present.cpp'), read('gpu', 'd3d', 'hooks', 'device.cpp'), read('display_sync.cpp')


def body(text, head):
    a = text.index(head)
    return re.sub(r'//[^\n]*', '', text[a:text.index('\n}\n', a)])


def numbers(noter, frames=4):
    """Every number a frame's note can get, less the frame's own (0: right), over the orders of the two threads. noter: 'caller' or 'stage'
    (after the count), 'stage early' (before it)."""
    seen, done = set(), set()

    def step(handed, waits_note, stage_at, count):
        # the drawing thread: hands present 'handed + 1' when the stage is done with the one before, then notes it if it is the caller's to note
        state = (handed, waits_note, stage_at, count)
        if state in done:
            return
        done.add(state)
        if waits_note:
            seen.add(count - handed)
            step(handed, False, stage_at, count)
        elif handed < frames and stage_at == handed * 2:
            step(handed + 1, noter == 'caller', stage_at, count)
        if stage_at < handed * 2:  # the stage: two steps a present, the count and the note
            frame = stage_at // 2 + 1
            first = stage_at % 2 == 0
            if noter == 'stage early':
                if first:
                    seen.add(count - frame)
                step(handed, waits_note, stage_at + 1, count + (not first))
            else:
                if not first and noter == 'stage':
                    seen.add(count - frame)
                step(handed, waits_note, stage_at + 1, count + first)
    step(0, False, 0, 0)
    return seen


def who_notes(present, device):
    """What the source does with an image whose present is the stage's."""
    by = body(present, 'void NotePresentedBy(')
    calls = re.findall(r'NotePresentFence\(fence\)|display_sync::NotePresented\(shown\)', by)
    stage = all('NotePresentedBy(args.fence, args.shown);' in body(present, h) and 'NotePresentFence(' not in body(present, h)
                for h in ('void StagePresentCall(const void *a) {', 'void StageLsfgCall(const void *a) {'))
    present_first = all(body(present, h).index(p) < body(present, h).index('NotePresentedBy(') if 'NotePresentedBy(' in body(present, h) else False
                        for h, p in (('void StagePresentCall(const void *a) {', '->present(args.image_index'), ('void StageLsfgCall(const void *a) {', 'SubmitFrame(')))
    a = re.search(r'hold_at_queue[^\]\n]*\] = g_swap_switches;', device).start()  # (port 2280 has one more behind it)
    job = re.sub(r'//[^\n]*', '', device[a:device.index('}, &args);', a)])
    notes = job.count('banjo::display_sync::NotePresented(swap_ordinal);')
    asked = len(re.findall(r'if \(!Video::PresentNoted\(\)\)\s*banjo::display_sync::NotePresented\(swap_ordinal\);', job))
    if notes != asked:
        return 'caller'
    if not stage or not present_first or len(calls) != 2:
        return 'nobody'
    return 'stage' if calls[0].startswith('NotePresentFence') else 'stage early'


class Note(unittest.TestCase):
    def test_model(self):
        self.assertEqual(numbers('stage'), {0})
        self.assertIn(-1, numbers('caller'))  # the image before's
        self.assertIn(-1, numbers('stage early'))

    def test_source(self):
        self.assertEqual(who_notes(PRESENT, DEVICE), 'stage')
        self.assertEqual(numbers(who_notes(PRESENT, DEVICE)), {0})

    def test_planted(self):
        faults = [
            (PRESENT, DEVICE.replace('if (!Video::PresentNoted())', '')),
            (PRESENT, DEVICE.replace('if (!Video::PresentNoted())', '', 1)),
            (PRESENT.replace('  NotePresentFence(fence);\n  if (shown)\n    banjo::display_sync::NotePresented(shown);',
                             '  if (shown)\n    banjo::display_sync::NotePresented(shown);\n  NotePresentFence(fence);'), DEVICE),
            (PRESENT.replace('NotePresentedBy(args.fence, args.shown);', 'NotePresentFence(args.fence);', 1), DEVICE),
        ]
        for p, d in faults:
            self.assertNotEqual((p, d), (PRESENT, DEVICE))
            self.assertNotEqual(who_notes(p, d), 'stage')

    def test_the_swap_reaches_the_stage_and_no_repaint(self):
        self.assertIn('images, g_shown_swap};', PRESENT)
        self.assertIn('.get(), swap, g_shown_swap};', PRESENT)
        b = body(PRESENT, 'void Video::Present(const PresentImage *image, uint64_t swap) {')
        order = ['g_present_noted = false;', 'return;', 'g_shown_swap = banjo::display_sync::NotesAtTheQueue() ? detail::PresentingSwap() : 0;', 'PresentLocked(s, image, swap);',
                 'g_present_noted = g_present_staged && g_shown_swap;', 'g_shown_swap = 0;']
        self.assertEqual(sorted(order, key=b.index), order)
        # the ordinal is named before the present, and only Present lends it to a present
        a = DEVICE.index('Video::NotePresentingSwap(swap_ordinal);')
        self.assertLess(a, DEVICE.index('Video::Present(image.texture ? &image : nullptr'))
        self.assertEqual(len(re.findall(r'g_shown_swap = ', PRESENT)), 3)  # its definition, Present's two
        self.assertIn('REXCVAR_DEFINE_BOOL(banjo_display_sync_note_at_queue, true,', SYNC)
        self.assertIn('static const bool on = REXCVAR_GET(banjo_display_sync_note_at_queue);', SYNC)


if __name__ == '__main__':
    unittest.main()
