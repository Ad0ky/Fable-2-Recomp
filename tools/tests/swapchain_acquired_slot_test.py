#!/usr/bin/env python3
"""fable2-nx (sync 76053388, 2026-12-30): Deko3DSwapChain::present refuses an image that was not the one acquired (acquiredSlot).
Every way an image is acquired for it has to say which: acquireTexture (dkQueueAcquireImage) and Deko3DAcquireImageOnCpu
(dkSwapchainAcquireImage, renut_present_cpu_acquire). The second did not after the sync: no frame was presented, the window ran out
of buffers and deko3d aborted (2359-0001)."""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
src = open(os.path.join(ROOT, 'app/thirdparty/plume/plume_deko3d_commands.cpp'), encoding='utf-8').read()
calls = [m.end() for m in re.finditer(r'\b(?:dkQueueAcquireImage|dkSwapchainAcquireImage)\([^;]*\);', src)]
bad = [src.count('\n', 0, at) + 1 for at in calls if not re.search(r'\bacquiredSlot = slot;', src[at:at + 600])]
assert 'if (acquiredSlot != int(textureIndex))' in src, 'present no longer checks the image: this test can go'
assert len(calls) >= 2, 'the acquires moved: %d found' % len(calls)
if bad:
    sys.exit('swapchain_acquired_slot: not told to present: the acquire at line(s) %s' % bad)
print('swapchain_acquired_slot: ok (%d acquires)' % len(calls))
