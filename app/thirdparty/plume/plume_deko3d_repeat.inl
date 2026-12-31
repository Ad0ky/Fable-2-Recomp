// banjo-nx (2026-12-30, the GPU round: banjo_gpu2_repeat_resolves, A/B 4331): copies that only repeat an earlier one, left out by the GPU when
// none of the draws in between passed a sample. The rules and why it is exact: plume_deko3d_repeat_copies.h. Included by
// plume_deko3d_commands.cpp inside namespace plume, and by tools/tests/repeat_copies_test.py with a stand-in for deko3d.
//
// A list has one page of its own for the counts, a window of eight reports each, neither the CPU nor the GPU caches: read and set back when the
// list is begun again (its GPU work is done by then).

    static constexpr uint32_t RepeatWindowBytes = Deko3DRepeatCopies::kReports * Deko3DRepeatCopies::kReportBytes;
    static constexpr uint32_t RepeatWindows = DK_MEMBLOCK_ALIGNMENT / RepeatWindowBytes;
    static_assert(RepeatWindows <= Deko3DCommandList::kRepeatWindows);

    static std::atomic<uint64_t> g_repeats[Deko3DRepeatStats::kCount] = {};
    static bool g_repeatCheck = false;
    static void countRepeats(Deko3DRepeatStats::Kind kind, uint64_t n) {
        g_repeats[kind].store(g_repeats[kind].load(std::memory_order_relaxed) + n, std::memory_order_relaxed);
    }
    void Deko3DRepeatCopyStats(Deko3DRepeatStats &to) {
        for (uint32_t k = 0; k < Deko3DRepeatStats::kCount; k++)
            to.n[k] = g_repeats[k].load(std::memory_order_relaxed);
    }
    void Deko3DSetRepeatCopyCheck(bool on) { g_repeatCheck = on; }

    static volatile uint64_t *repeatReports(const Deko3DCommandList *cl, uint32_t window) {
        return reinterpret_cast<volatile uint64_t *>(static_cast<uint8_t *>(dkMemBlockGetCpuAddr(cl->repeatBlock)) + window * RepeatWindowBytes);
    }
    static DkGpuAddr repeatAddress(const Deko3DCommandList *cl, uint32_t report) {
        return dkMemBlockGetGpuAddr(cl->repeatBlock) + (cl->repeatUsed - 1) * RepeatWindowBytes + report * Deko3DRepeatCopies::kReportBytes;
    }
    // The samples that passed so far, into a report of the window that is open.
    static void reportRepeat(const Deko3DCommandList *cl, uint32_t report) {
        dkCmdBufReportCounter(cl->cmd, DkCounter_SamplesPassed, repeatAddress(cl, report));
    }

    // Room for one more window.
    [[gnu::noinline, gnu::cold]] bool Deko3DCommandList::repeatRoom() {
        if (!repeatBlock && !repeatFailed) {
            repeatBlock = device->makeBlock(DK_MEMBLOCK_ALIGNMENT, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuUncached, "counts between copies");
            repeatFailed = !repeatBlock;
            for (uint32_t w = 0; repeatBlock && w < RepeatWindows; w++)
                Deko3DResetRepeats(repeatReports(this, w));
        }
        return repeatBlock && repeatUsed < RepeatWindows;
    }

    // setFramebuffer's targets.
    [[gnu::noinline, gnu::cold]] void Deko3DCommandList::repeatTargets(const Deko3DFramebuffer *f) {
        uint32_t ids[9], count = 0;
        for (uint32_t i = 0; i < f->colorCount && i < 8; i++)
            if (f->colorTextures[i])
                ids[count++] = f->colorTextures[i]->serial;
        if (f->hasDepth && f->depthTexture)
            ids[count++] = f->depthTexture->serial;
        if (repeats.targets(ids, count)) {
            if (repeatRoom()) {
                repeatDrawn[repeatUsed++] = 0;
                reportRepeat(this, 0);
            } else {
                repeats.clear();
            }
        }
        repeatAny = repeats.any();
    }

    // Written by something that is no draw.
    [[gnu::noinline, gnu::cold]] void Deko3DCommandList::repeatWritten(const Deko3DTexture *t) {
        if (t)
            repeats.written(t->serial);
        repeatAny = repeats.any();
    }
    // A clear of the bound targets: which of them, and which part, does not matter.
    [[gnu::noinline, gnu::cold]] void Deko3DCommandList::repeatCleared() {
        const Deko3DFramebuffer *const f = framebuffer;
        for (uint32_t i = 0; f && i < f->colorCount && i < 8; i++)
            repeatWritten(f->colorTextures[i]);
        if (f && f->hasDepth)
            repeatWritten(f->depthTexture);
    }

    // begin: what the GPU made of the list's windows, and the places as they were.
    [[gnu::noinline, gnu::cold]] void Deko3DCommandList::repeatRead() {
        for (uint32_t w = 0; w < repeatUsed; w++) {
            const Deko3DRepeatResult r = Deko3DReadRepeats(repeatReports(this, w), repeatDrawn[w]);
            countRepeats(Deko3DRepeatStats::kWindows, 1);
            if (repeatDrawn[w]) {
                countRepeats(Deko3DRepeatStats::kAsked, repeatDrawn[w]);
                countRepeats(Deko3DRepeatStats::kNothing, r.nothing ? repeatDrawn[w] : 0);
                countRepeats(Deko3DRepeatStats::kLeftOut, r.leftOut);
                countRepeats(Deko3DRepeatStats::kWrong, r.wrong);
            }
            if (repeatCheckBytes && repeatCheckWindow == w) {
                countRepeats(Deko3DRepeatStats::kChecked, 1);
                if (r.nothing) {  // the copy was made: the texels before it and behind it
                    const uint8_t *const was = static_cast<const uint8_t *>(dkMemBlockGetCpuAddr(repeatCheckBlock)), *const is = was + repeatCheckBytes;
                    countRepeats(Deko3DRepeatStats::kCompared, 1);
                    countRepeats(Deko3DRepeatStats::kDiffer, memcmp(was, is, repeatCheckBytes) != 0);
                    countRepeats(Deko3DRepeatStats::kFlat, !memcmp(is, is + 4, repeatCheckBytes - 4));
                }
            }
            Deko3DResetRepeats(repeatReports(this, w));
        }
        repeatUsed = 0;
        repeatCheckBytes = 0;
    }

    // All that the draw of a copy is made of; false: something this does not know.
    static bool repeatWay(const Deko3DCommandList *cl, Deko3DRepeatCopies::Way &way, DkPrimitive prim, uint32_t vertexCount, uint32_t instanceCount,
                          uint32_t startVertex, uint32_t startInstance) {
        const Deko3DPipelineLayout *const layout = cl->graphicsLayout;
        const Deko3DFramebuffer *const f = cl->framebuffer;
        // The copy's target, alone: a second one (a depth resolve's words) holds what this does not follow.
        if (!f || f->hasDepth || f->colorCount != 1 || !f->colorTextures[0] || f->colorTextures[0]->serial != cl->repeats.to)
            return false;
        if (!layout || layout->pushRanges.size() != 1 || (layout->pushRanges[0].offset & 3u) || layout->pushRanges[0].size > sizeof(way.push) ||
            layout->pushRanges[0].offset + layout->pushRanges[0].size > sizeof(cl->pushWords) || cl->scissorCount != 1 || cl->viewportCount != 1)
            return false;
        way.pipeline = uint64_t(reinterpret_cast<uintptr_t>(cl->graphicsPipeline));
        way.layout = uint64_t(reinterpret_cast<uintptr_t>(layout));
        const uint32_t draw[5] = {uint32_t(prim), vertexCount, instanceCount, startVertex, startInstance};
        memcpy(way.draw, draw, sizeof(draw));
        const DkScissor &s = cl->scissors[0];
        const uint32_t scissor[4] = {s.x, s.y, s.width, s.height};
        memcpy(way.scissor, scissor, sizeof(scissor));
        const DkViewport &v = cl->viewports[0];
        const float viewport[6] = {v.x, v.y, v.width, v.height, v.near, v.far};
        memcpy(way.viewport, viewport, sizeof(viewport));
        way.flipped = cl->viewportsFlipped;
        memcpy(way.push, reinterpret_cast<const uint8_t *>(cl->pushWords) + layout->pushRanges[0].offset, layout->pushRanges[0].size);
        return true;
    }

    // The check (Deko3DSetRepeatCopyCheck): the target's texels before the copy and behind it, for the CPU to compare once the list has run. The copy
    // is made whatever the counts say. One a list; false: not this one.
    [[gnu::noinline, gnu::cold]] bool Deko3DCommandList::repeatCheck(const Deko3DTexture *t) {
        const uint32_t bytes = t->desc.width * t->desc.height * RenderFormatSize(t->desc.format);
        const bool turn = ++repeatCheckTurn % 7 == 0;  // (counted when one is taken already, too: or the first copy of a pair would always be the one)
        if (!turn || repeatCheckBytes || bytes < 8 || bytes > (16u << 20))
            return false;
        if (!repeatCheckBlock || repeatCheckRoom < 2 * bytes) {
            if (repeatCheckBlock)
                device->retire({}, repeatCheckBlock);
            repeatCheckRoom = alignUp(2 * bytes, DK_MEMBLOCK_ALIGNMENT);
            repeatCheckBlock = device->makeBlock(repeatCheckRoom, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuUncached, "copies compared");
            if (!repeatCheckBlock) {
                repeatCheckRoom = 0;
                return false;
            }
        }
        repeatCheckBytes = bytes;
        repeatCheckWindow = repeatUsed - 1;
        return true;
    }
    static void repeatReadBack(Deko3DCommandList *cl, const Deko3DTexture *t, uint32_t place) {
        cl->emitBarrier(DkBarrier_Full, DkInvalidateFlags_Image);
        const DkImageView view = t->defaultView();
        const DkImageRect all = {0, 0, 0, t->desc.width, t->desc.height, 1};
        const DkCopyBuf to = {dkMemBlockGetGpuAddr(cl->repeatCheckBlock) + place * cl->repeatCheckBytes, 0, 0};
        dkCmdBufCopyImageToBuffer(cl->cmd, &view, &all, &to, 0);
        cl->emitBarrier(DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    }

    // The draw Deko3DRepeatCopyNext spoke of. false: it is still to be drawn, as any other.
    [[gnu::noinline, gnu::cold]] bool Deko3DCommandList::repeatDraw(DkPrimitive prim, uint32_t vertexCount, uint32_t instanceCount, uint32_t startVertex,
                                                                     uint32_t startInstance) {
        Deko3DRepeatCopies::Way way;
        if (!repeatWay(this, way, prim, vertexCount, instanceCount, startVertex, startInstance)) {
            repeats.clear();  // (as in Deko3DRepeatCopyNext)
            return false;
        }
        const Deko3DTexture *const t = framebuffer->colorTextures[0];
        uint8_t &drawn = repeatDrawn[repeatUsed ? repeatUsed - 1 : 0];
        bool done = false;
        if (repeats.same(way) && repeatUsed && drawn < Deko3DRepeatCopies::kEach) {
            if (g_repeatCheck && repeatCheck(t)) [[unlikely]] {
                repeatReadBack(this, t, 0);
                dkCmdBufDraw(cmd, prim, vertexCount, instanceCount, startVertex, startInstance);
                repeatReadBack(this, t, 1);
                done = true;
            } else {
                const uint32_t first = 2 + 2 * drawn;
                reportRepeat(this, first);
                if (uint32_t *w = ownRoom(this, 12)) {
                    // The condition holds for this draw alone: on and off in one piece with it.
                    w = words::DrawIfDiffer(w, repeatAddress(this, 0));
                    w = words::Draw(w, prim, vertexCount, instanceCount, startVertex, startInstance);
                    words::Done(cmd, words::DrawAlways(w));
                } else {
                    dkCmdBufDraw(cmd, prim, vertexCount, instanceCount, startVertex, startInstance);
                }
                reportRepeat(this, first + 1);
                drawn++;
                done = true;
            }
        }
        repeats.drawn(way);
        repeatAny = true;
        nextDraw = kNextRepeat;  // (a second draw before the renderer says that the copy is done: into the same target, which is then forgotten)
        return done;
    }

    void Deko3DRepeatCopyNext(RenderCommandList *commandList, const RenderTexture *from, const RenderTexture *to) {
        Deko3DCommandList *const cl = static_cast<Deko3DCommandList *>(commandList);
        if (!cl)
            return;
        const Deko3DTexture *const f = static_cast<const Deko3DTexture *>(from), *const t = static_cast<const Deko3DTexture *>(to);
        const Deko3DOptions &o = Deko3DGetOptions();
        const auto plain = [](const Deko3DTexture *x) {
            return x->valid && x->type == DkImageType_2D && !x->aliasOf && !x->rowAlias &&
                   !(x->desc.flags & (RenderTextureFlag::UNORDERED_ACCESS | RenderTextureFlag::STORAGE));  // (a shader's own writes no count sees)
        };
        if (!f || !t || f == t || !cl->open || !cl->ownWords || cl->prePass || cl->condNext || g_deko3dAblate || uint32_t(o.tiledCache) | o.tiledPasses ||
            !plain(f) || !plain(t)) {
            // Spoken of and not drawn as this knows it: nothing is known of its target, and draws may go on into the source without a bind, behind a
            // second count.
            if (cl->repeats.to)
                cl->repeats.clear();
            if (cl->nextDraw == Deko3DCommandList::kNextRepeat)
                cl->nextDraw = cl->restDraw;
            return;
        }
        if (cl->nextDraw != cl->restDraw)  // (something else is said of the next draw already)
            return;
        if (cl->repeats.next(f->serial, t->serial)) {
            // Behind the last draw into the source and before anything of the copy, whose own wait for those draws is part of this one: idle, the GPU
            // has written the count when it reads the two.
            reportRepeat(cl, 1);
            if (o.mergeBarriers) {
                cl->holdBarrier(DkBarrier_Primitives, 0, Deko3DWhyBuffer);
            } else {
                cl->flushBarriers();
                cl->emitBarrier(DkBarrier_Primitives, 0);
            }
        }
        cl->repeatAny = true;
        cl->nextDraw = Deko3DCommandList::kNextRepeat;
        cl->drawNews = Deko3DCommandList::kDrawNews;  // port 1663
    }
