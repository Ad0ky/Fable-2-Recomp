// Port 2173 (2026-12-30; Deko3DOptions::prePass, renut_pre_pass; its rules: plume_deko3d_pre_pass_rules.h). Part of plume_deko3d_commands.cpp.
//
// Of a view's opaque draws a few large ones hide much of the rest, which is shaded all the same when it comes first. Those few are drawn
// twice: into the depth alone in front of the view, and as ever at their place. The renderer's own thread learns nothing of it.
//
// Where they go. A list is cut before the first draw of a group that matters: what is recorded so far becomes a piece of its own. Behind it
// runs the 'aside', a command buffer that takes the chosen draws while the list goes on recording the view; then the list's next piece. All
// of them are submitted together, in that order: nothing is recorded twice but the chosen draws, nothing waits, no draw comes later than it did.
// The GPU keeps its state from one piece to the next: what an aside changes is said again right at the cut (prePassRestate).
//
// The constants. The renderer pushes them into the command stream, into buffers that hold what the last push left: in front of the view they are
// those of the draws before it. So each push is kept here too (prePassKept: the words of the few buffers pushed into, and which 64 bytes changed),
// and the aside pushes what a draw's vertex shader may read into copies of those buffers of its own.
//
// Which draws. The GPU counts the samples a draw passes, a few draws a frame; four frames later they are read (Deko3DPrePassFrameEnds).

    Deko3DPrePassStats g_deko3dPrePass;
    static std::atomic<const Deko3DTexture *> g_prePassHeld{nullptr};
    static constexpr uint64_t kPrePassWorthHolding = 100000;  // samples a view's chosen draws pass

    // What all lists have together (one is recorded at a time; two at once end it: PrePassShared::Mine).
    struct PrePassShared {
        static constexpr uint32_t kKept = 8, kKeptBytes = 8192;
        static constexpr uint32_t kFrames = 4, kReports = 4096, kRows = 256, kChecks = 512, kViews = 64;
        static constexpr uint32_t kCopyBytes = kKept * kKeptBytes, kReportBytes = kFrames * kReports * 16;
        static constexpr uint16_t kNone = 0xFFFF;
        // A buffer the renderer pushes its constants into: its words behind the last push, and the 64 bytes that its copy on the GPU has not got.
        struct Kept {
            uint64_t address = 0;
            uint32_t bytes = 0;
            uint64_t dirty[2] = {};
            alignas(64) uint32_t words[kKeptBytes / 4] = {};
        };
        struct Row {  // a draw whose samples are counted: from report 'from' to 'to'; its group began at 'start'
            uint32_t entry, tag;
            uint16_t start, from, to;
            float bar;
        };
        struct Check {  // Deko3DOptions::prePassCheck: a draw's reports in the aside and in the view
            uint16_t at[4];
            bool behind;
            uint32_t count, first;
            char name[52];
        };
        struct Frame {
            uint32_t rows = 0, checks = 0;
            Row row[kRows];
        };
        Deko3DPrePassChoice choice;
        Kept kept[kKept];
        uint32_t keptCount = 0, changes = 1;  // (changes: of what is kept)
        uint8_t near[16] = {};                // by its address (Near): which one it was last
        const Deko3DCommandList *owner = nullptr;
        bool lost = false;
        DkGpuAddr copies = 0, reports = 0;
        volatile uint64_t *words = nullptr;  // the reports: the counter, then the time
        uint32_t frame = 0, reportAt = 0;
        uint16_t chosenIn[kViews] = {};  // the last frame a view had a chosen draw
        struct { const Deko3DTexture *depth; uint64_t samples; } gain[4] = {};
        Frame frames[kFrames];
        std::unique_ptr<Check[]> checks;
        // The occlusion queries that count now: a list may end inside one, and one may lie in another (renut's own draws taken off a game's).
        struct { uint32_t index, frame; } queries[4];
        uint32_t queryCount = 0;
        void Query(uint32_t index) {  // (the even report begins one, the odd one behind it ends it)
            uint32_t left = 0;
            for (uint32_t i = 0; i < queryCount; i++) {
                if (queries[i].index != (index & ~1u) && frame - queries[i].frame < 30)  // (one that is never ended is forgotten)
                    queries[left++] = queries[i];
            }
            if (!(index & 1u) && left < 4)
                queries[left++] = {index, frame};
            queryCount = left;
        }

        void Lose(const char *why) {
            if (!lost)
                logf("pre-pass: off from here on: %s", why);
            lost = true;
        }
        // (mixed: buffers start at whole pages, so the low bits are the same for all)
        static uint32_t Near(uint64_t address) { return uint32_t(address >> 8) * 0x9E3779B9u >> 28; }
        bool Mine(const Deko3DCommandList *list) {
            if (owner == list) [[likely]]
                return !lost;
            if (owner)
                Lose("two command lists take constants at the same time");
            owner = list;
            return !lost;
        }
        // What is in a buffer before anything is pushed into it: seen by the CPU, or nothing yet in plume's own two. false: not known.
        static bool First(Deko3DDevice *device, uint64_t address, uint32_t from, uint32_t to, uint32_t *words) {
            DkGpuAddr base = 0;
            uint32_t size = 0;
            const uint8_t *cpu = nullptr;
            if (!device->findBuffer(address, base, size, cpu))
                return address == device->pushAddr || address == device->texSizeAddr;
            const uint64_t at = address - base;
            if (!cpu)
                return false;
            if (at + from < size)
                memcpy(words + from / 4, cpu + at + from, std::min<uint64_t>(to - from, size - at - from));
            return true;
        }
        Kept *Find(Deko3DDevice *device, uint64_t address, uint32_t bytes) {
            bytes = std::min(alignUp(bytes, 256), kKeptBytes);
            uint32_t i = 0;
            while (i < keptCount && kept[i].address != address)
                i++;
            if (i == kKept)
                return nullptr;
            if (i == keptCount || kept[i].bytes < bytes) {
                for (uint32_t k = 0; k < keptCount; k++) {
                    if (k != i && address < kept[k].address + kept[k].bytes && kept[k].address < address + bytes) {
                        Lose("two of the buffers constants are pushed into lie one over the other");
                        return nullptr;
                    }
                }
                const uint32_t had = i < keptCount ? kept[i].bytes : 0;
                if (!First(device, address, had, bytes, kept[i].words))
                    return nullptr;
                keptCount = std::max(keptCount, i + 1);
                kept[i].address = address;
                kept[i].bytes = bytes;
                kept[i].dirty[0] = kept[i].dirty[1] = ~0ull;
                changes++;
            }
            near[Near(address)] = uint8_t(i);
            return &kept[i];
        }
        // Where the aside finds a uniform buffer of the view: 'which' the kept one it lies in, and there its copy; else (kKept) as it is.
        bool Place(const DkBufExtents &e, uint64_t strange, DkGpuAddr &to, uint8_t &which) const {
            which = kKept;
            for (uint32_t i = 0; i < keptCount; i++) {
                const uint64_t in = e.addr - kept[i].address;
                if (in < kept[i].bytes) {
                    which = uint8_t(i);
                    to = copies + uint64_t(i) * kKeptBytes + in;
                    if (in + e.size > kKeptBytes)
                        return false;
                } else if (kept[i].address - e.addr < e.size) {
                    return false;  // (one begins inside)
                }
            }
            if (which != kKept)
                return true;
            to = e.addr;
            return !(strange & Pages(e.addr, e.size));
        }
        // The pages of 64 KB a range lies in, as bits of a filter.
        static uint64_t Pages(uint64_t address, uint32_t size) {
            return 1ull << (address >> 16 & 63) | 1ull << (address + size - 1 >> 16 & 63);
        }
        // The samples passed so far, once the draws before are done: its place among this frame's, or kNone.
        uint16_t Report(DkCmdBuf cmd) {
            if (reportAt >= kReports)
                return kNone;
            const uint32_t at = frame % kFrames * kReports + reportAt;
            words[at * 2 + 1] = 0;  // (its time: written with it)
            dkCmdBufReportCounter(cmd, DkCounter_SamplesPassed, reports + uint64_t(at) * 16);
            return uint16_t(reportAt++);
        }
    };
    // A list's own.
    struct Deko3DPrePass {
        static constexpr uint32_t kMostCuts = 24, kAsideBlock = 128u << 10;
        std::unique_ptr<Deko3DCommandList> aside;  // (never begun as a list: its command buffer, its memory, what is bound in it)
        DkCmdList pieces[2 * kMostCuts] = {};
        uint32_t pieceCount = 0, cuts = 0;
        bool on = false;
        bool begun = false;   // the aside has memory for this list
        bool open = false;    // a piece of it is being recorded
        bool cut = false;     // the group has its place for one
        bool behind = false;  // Deko3DOptions::prePassCheck: the piece goes behind the group, and may pass nothing there
        bool biasKnown = false, asideBiasKnown = false;
        float bias[3] = {}, asideBias[3] = {};  // setDepthBias's
        uint16_t start = PrePassShared::kNone;  // the group's first report
        uint32_t sampleMask = 0;
        uint64_t strange = 0;  // the pages pushed into since the cut that are not kept
        uint64_t codeSeen = 0;
        Deko3DPrePassGroup group;
        // Where the aside found each uniform buffer last (PrePassShared::Place, as long as nothing else is kept).
        DkBufExtents placed[16] = {};
        DkGpuAddr place[16] = {};
        uint8_t which[16] = {};
        uint32_t placedBy = 0;
    };

    [[gnu::noinline, gnu::cold]] static void deletePrePass(Deko3DPrePass *p) { delete p; }
    [[gnu::noinline]] static void prePassBias(Deko3DPrePass *p, float bias, float clamp, float slope) {
        p->bias[0] = bias;
        p->bias[1] = clamp;
        p->bias[2] = slope;
        p->biasKnown = true;
    }
    [[gnu::noinline]] static void prePassSubmit(DkQueue queue, const Deko3DPrePass &p) {
        for (uint32_t i = 0; i < p.pieceCount; i++)
            dkQueueSubmitCommands(queue, p.pieces[i]);
    }

    // Where the words of a push are kept, to be written by the caller; null: they are not (and what they are pushed into is noted).
    [[gnu::noinline]] static uint32_t *prePassKeptSlow(Deko3DCommandList *list, uint64_t address, uint32_t uboSize, uint32_t offset, uint32_t size) {
        PrePassShared &g = *g_prePass;
        if (!g.Mine(list))
            return nullptr;
        PrePassShared::Kept *const k = g.Find(list->device, address, uboSize);
        if (!k || offset + size > k->bytes || (offset & 3)) [[unlikely]] {
            list->prePass->strange |= PrePassShared::Pages(address + offset, size);
            if (k && offset < k->bytes)
                g.Lose("constants pushed over the end of what is kept");
            return nullptr;
        }
        for (uint32_t line = offset / 64, end = (offset + size + 63) / 64; line < end; line++)
            k->dirty[line / 64] |= 1ull << line % 64;
        return k->words + offset / 4;
    }
    [[gnu::noinline]] static uint32_t *prePassKept(Deko3DCommandList *list, uint64_t address, uint32_t uboSize, uint32_t offset, uint32_t size) {
        PrePassShared &g = *g_prePass;
        PrePassShared::Kept &k = g.kept[g.near[PrePassShared::Near(address)]];
        const uint32_t first = offset / 64, more = (offset + size - 1) / 64 - first;
        if (uint32_t(k.address != address) | uint32_t(g.owner != list) | uint32_t(g.lost) | uint32_t(offset + size > k.bytes) | (offset & 3) |
            uint32_t(first % 64 + more > 63)) [[unlikely]]
            return prePassKeptSlow(list, address, uboSize, offset, size);
        k.dirty[first / 64] |= ~0ull >> (63 - more) << first % 64;
        return k.words + offset / 4;
    }

    [[gnu::noinline, gnu::cold]] static PrePassShared *prePassStart(Deko3DDevice *device) {
        auto *const g = new PrePassShared;
        const DkMemBlock copies = device->makeBlock(alignUp(PrePassShared::kCopyBytes, DK_MEMBLOCK_ALIGNMENT),
                                                    DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, "pre-pass");
        // (not in the GPU's cache: a report stays in there until something flushes it, and is read late or never; port 1093)
        const DkMemBlock reports = device->makeBlock(alignUp(PrePassShared::kReportBytes, DK_MEMBLOCK_ALIGNMENT),
                                                     DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuUncached, "pre-pass");
        if (copies && reports) {
            memset(dkMemBlockGetCpuAddr(copies), 0, PrePassShared::kCopyBytes);
            memset(dkMemBlockGetCpuAddr(reports), 0, PrePassShared::kReportBytes);
            g->copies = dkMemBlockGetGpuAddr(copies);
            g->reports = dkMemBlockGetGpuAddr(reports);
            g->words = static_cast<volatile uint64_t *>(dkMemBlockGetCpuAddr(reports));
            if (Deko3DGetOptions().prePassCheck)
                g->checks.reset(new PrePassShared::Check[PrePassShared::kFrames * PrePassShared::kChecks]);
        } else {
            g->Lose("no memory");
        }
        if (g_prePassLate)
            g->Lose("lists were recorded before it was turned on (renut_pre_pass is read at the start)");
        return g;
    }

    // begin(), behind all it sets.
    [[gnu::noinline, gnu::cold]] static void prePassBegins(Deko3DCommandList *cl) {
        if (!g_prePass)
            g_prePass = prePassStart(cl->device);
        PrePassShared &g = *g_prePass;
        if (!cl->prePass)
            cl->prePass = new Deko3DPrePass;
        Deko3DPrePass &s = *cl->prePass;
        if (g.owner == cl)
            g.owner = nullptr;
        s.pieceCount = s.cuts = 0;
        s.begun = s.open = s.cut = s.biasKnown = false;
        s.strange = 0;
        s.start = PrePassShared::kNone;
        s.group = {};
        cl->nextDraw = cl->restDraw = Deko3DCommandList::kNextPlain;
        if (g.lost) {
            s.on = false;
            return;
        }
        cl->ownWords |= Deko3DCommandList::kKeep;
        s.on = Deko3DGetOptions().prePassOn && (cl->ownWords & Deko3DCommandList::kOwn) && cl->stateWords && !g_deko3dAblate;
        if (s.on && !s.aside) {
            s.aside = std::make_unique<Deko3DCommandList>(cl->queue);
            s.aside->blockBytes = Deko3DPrePass::kAsideBlock;
        }
    }

    // What an aside changed of the GPU's state, as the list left it ('mask': the sample mask as well).
    [[gnu::noinline]] static void prePassRestate(Deko3DCommandList *cl, bool mask) {
        Deko3DPrePass &s = *cl->prePass;
        const Deko3DGraphicsPipeline *const p = cl->graphicsPipeline;
        const uint32_t bias = cl->boundGroups[7], state = cl->boundState;
        cl->boundShaders[0] = cl->boundShaders[1] = cl->boundShaders[2] = cl->boundShaders[3] = cl->boundShaders[4] = kDeko3DShadersUnknown;  // fable2-nx: five
        for (const uint32_t group : {0, 1, 3, 5, 7})
            cl->boundGroups[group] = 0;
        cl->boundState = 0;
        cl->boundVertex = 0;
        cl->attribsSet = words::kAttribs;
        cl->buffersSet = words::kBuffers;
        cl->graphicsPipeline = nullptr;
        if (p)
            cl->Deko3DCommandList::setPipeline(p);
        if (bias) {
            if (cl->boundGroups[7] != bias && bias < Deko3DStateLines) {
                ownReplay(cl, g_deko3dStateLines[bias] + 1, g_deko3dStateLines[bias][0]);
                cl->boundGroups[7] = bias;
            }
        } else if (s.biasKnown) {
            dkCmdBufSetDepthBias(cl->cmd, s.bias[0], s.bias[1], s.bias[2]);
            cl->boundGroups[7] = 0;
        }
        if (!p || !p->valid || !state)  // (something was set by itself: the next pipeline looks at each group, as it would have)
            cl->boundState = 0;
        if (cl->indexAddress) {
            const uint32_t format = cl->boundIndexFormat;
            if (uint32_t *const w = ownRoom(cl, 4))
                words::Done(cl->cmd, words::BindIdxBuffer(w, format, cl->indexAddress));
            else
                dkCmdBufBindIdxBuffer(cl->cmd, DkIdxFormat(format), cl->indexAddress);
        }
        PLUME_FEW_TURNS
        for (uint32_t left = cl->boundVtxValid; left; left &= left - 1) {
            const uint32_t slot = uint32_t(__builtin_ctz(left));
            const DkBufExtents &b = cl->boundVtx[slot];
            if (uint32_t *const w = ownRoom(cl, 6))
                words::Done(cl->cmd, words::BindVtxBuffer(w, slot, b.addr, b.size));
            else
                dkCmdBufBindVtxBuffers(cl->cmd, slot, &b, 1);
        }
        if (cl->viewportCount) {
            const DkViewport &v = cl->viewports[0];
            const bool flipped = cl->viewportsFlipped & 1u;
            if (uint32_t *const w = ownRoom(cl, 12)) {
                words::Done(cl->cmd, words::SetViewport(w, 0, v.x, v.y, v.width, v.height, v.near, v.far, flipped));
            } else {
                dkCmdBufSetViewports(cl->cmd, 0, &v, 1);
                if (flipped)
                    flipViewport(cl->cmd, 0, v);
            }
        }
        if (const uint64_t set = cl->scissorSet; set != Deko3DCommandList::kScissorUnknown) {
            const uint32_t two[3] = {words::Each(0x381, 2), uint32_t(set), uint32_t(set >> 32)};
            ownReplay(cl, two, 3);
        } else {
            cl->restoreScissors();
        }
        if (cl->boundRestart != 1)
            dkCmdBufSetPrimitiveRestart(cl->cmd, cl->boundRestart != 0, cl->boundRestart);
        if (cl->boundUserClip >= 0)
            ownRegister(cl, 0x544u, uint32_t(cl->boundUserClip));
        if (mask)  // (none set yet: every sample)
            dkCmdBufSetSampleMask(cl->cmd, cl->sampleMaskSet & 0xFFFFu);
        cl->graphicsUbo.bound &= ~0xFFFFull;  // the vertex shader's
        cl->graphicsSsbo.bound &= ~0xFFFFull;
        cl->graphicsBuffersDirty = true;
        if (p && p->valid)
            cl->bindChangedBuffers();
        cl->drawNews = Deko3DCommandList::kDrawNews;
    }

    // The group ends here: what was recorded aside goes to its place among the pieces.
    [[gnu::noinline]] void Deko3DPrePassEnd(Deko3DCommandList &list, uint32_t cause) {
        Deko3DPrePass &s = *list.prePass;
        if (s.open) {
            Deko3DCommandList::addStat(g_deko3dPrePass.closes[cause]);
            const auto keep = [&](DkCmdList piece) {
                if (piece)
                    s.pieces[s.pieceCount++] = piece;
            };
            if (s.behind) {
                restPlain(&list);  // banjo-nx (2026-12-30, g7): the aside's draws come here
                list.plain.Forget();
                keep(dkCmdBufFinishList(list.cmd));
            }
            keep(dkCmdBufFinishList(s.aside->cmd));
            s.open = false;
            if (s.behind)
                prePassRestate(&list, true);
        }
        s.cut = false;
        s.start = PrePassShared::kNone;
        s.group = {};
    }

    // An occlusion query begins or ends: the draws it counts pass what they pass today, so nothing goes in front of them.
    [[gnu::noinline]] static void prePassQuery(Deko3DCommandList &list, uint32_t index) {
        Deko3DPrePassEnd(list, Deko3DPrePassStats::kQuery);
        g_prePass->Query(index);
    }

    // end(), before its list is handed over: the aside's words to memory.
    [[gnu::noinline]] static void prePassListEnds(Deko3DCommandList *cl) {
        Deko3DPrePass &s = *cl->prePass;
        if (s.begun && s.aside->cachedList)
            s.aside->endCached();
        s.begun = false;
        if (g_prePass->owner == cl)
            g_prePass->owner = nullptr;
    }

    // setFramebuffer, before anything of it: other targets end the group; whether draws into the new ones are looked at.
    [[gnu::noinline]] static void prePassTargets(Deko3DCommandList *cl, const Deko3DFramebuffer *f) {
        const Deko3DFramebuffer *const before = cl->framebuffer;
        if (!f || !before || f->serial != before->serial)
            Deko3DPrePassEnd(*cl, Deko3DPrePassStats::kTargets);
        const uint8_t rest = cl->prePass->on && f && f->hasDepth && f->channels ? Deko3DCommandList::kNextPrePass : Deko3DCommandList::kNextPlain;
        if (!cl->prePass->on && f && f->hasDepth && f->channels)
            Deko3DCommandList::addStat(g_deko3dPrePass.turned[Deko3DPrePassStats::kOff]);
        if (cl->nextDraw == cl->restDraw)  // (else the renderer said something of the next draw: it stays said)
            cl->nextDraw = rest;
        cl->restDraw = rest;
    }

    // The place for an aside: here. false: not possible at this draw.
    [[gnu::noinline]] static bool prePassCut(Deko3DCommandList *cl) {
        PrePassShared &g = *g_prePass;
        Deko3DPrePass &s = *cl->prePass;
        const uint32_t bias = cl->boundGroups[7];
        if (s.cuts >= Deko3DPrePass::kMostCuts || cl->viewportCount != 1 || cl->scissorSet == Deko3DCommandList::kScissorUnknown ||
            cl->tilePass.on || cl->tilePass.left || (bias ? bias >= Deko3DStateLines : !s.biasKnown))
            return false;
        s.cuts++;
        s.cut = true;
        s.behind = Deko3DGetOptions().prePassCheck && g.frame % 5 == 4;
        s.group = {};  // (what came before is drawn when the aside runs)
        s.strange = 0;
        s.sampleMask = cl->sampleMaskSet;
        s.codeSeen = cl->seenCode;
        if (s.behind)
            return true;
        if (const DkCmdList piece = dkCmdBufFinishList(cl->cmd))
            s.pieces[s.pieceCount++] = piece;
        prePassRestate(cl, false);
        s.start = g.Report(cl->cmd);
        return true;
    }

    // Room for 'count' words in the aside, with another block if need be.
    static inline uint32_t *prePassRoom(Deko3DCommandList &a, uint32_t count) {
        uint32_t *w = words::Room(a.cmd, count);
        if (!w) [[unlikely]] {
            a.addMemory(count * 4 + 64);
            w = words::Room(a.cmd, count);
        }
        return w;
    }

    // The aside's first draw of a group: nothing of what is bound is known, but that only the depth is drawn.
    [[gnu::noinline]] static void prePassOpen(Deko3DCommandList *cl) {
        Deko3DPrePass &s = *cl->prePass;
        Deko3DCommandList &a = *s.aside;
        if (!s.begun) {  // (as begin(): the list's last submission is done, and the aside's with it)
            s.begun = true;
            Deko3DCmdBufClear(a.cmd);
            a.memoryUsed = a.memoryCachedUsed = 0;
            a.cachedList = cl->cachedList;
            a.cachedChunk = nullptr;
            a.cachedWritten.clear();
            a.addMemory(0);
            a.ownWords = Deko3DCommandList::kOwn;
        }
        s.open = true;
        a.boundShaders[0] = kDeko3DShadersUnknown;
        std::fill(std::begin(a.boundGroups), std::end(a.boundGroups), 0);
        a.boundVertex = 0;
        a.attribsSet = words::kAttribs;
        a.buffersSet = words::kBuffers;
        a.boundVtxValid = 0;
        a.indexAddress = 0;
        a.graphicsUbo.valid = a.graphicsSsbo.valid = 0;
        a.viewportCount = 0;
        a.scissorSet = Deko3DCommandList::kScissorUnknown;
        a.boundRestart = 1;
        a.boundUserClip = -1;
        a.seenCode = s.codeSeen;
        s.asideBiasKnown = false;
        const DkColorWriteState none{};
        dkCmdBufBindColorWriteState(a.cmd, &none);
        dkCmdBufBindShaders(a.cmd, DkStageFlag_TessCtrl | DkStageFlag_TessEval | DkStageFlag_Geometry | DkStageFlag_Fragment, nullptr, 0);
        if (s.behind) {  // nothing may be nearer than what the group has left there
            DkDepthStencilState test;
            dkDepthStencilStateDefaults(&test);
            test.depthWriteEnable = false;
            test.depthCompareOp = s.group.way & Deko3DPrePassGroup::kGreater ? DkCompareOp_Greater : DkCompareOp_Less;
            dkCmdBufBindDepthStencilState(a.cmd, &test);
            dkCmdBufSetSampleMask(a.cmd, s.sampleMask & 0xFFFFu);  // (another one may have been set since)
        }
    }

    // The kept words of bytes 'from' to 'to' of a buffer that its copy has not got yet.
    [[gnu::noinline]] static bool prePassConstants(Deko3DCommandList &a, uint32_t which, uint32_t from, uint32_t to) {
        PrePassShared &g = *g_prePass;
        PrePassShared::Kept &k = g.kept[which];
        const uint32_t end = (to + 63) / 64;
        PLUME_FEW_TURNS
        for (uint32_t line = from / 64; line < end;) {
            const uint64_t left = k.dirty[line / 64] >> line % 64;
            if (!left) {
                line = (line / 64 + 1) * 64;
                continue;
            }
            line += uint32_t(__builtin_ctzll(left));
            const uint32_t begin = line;
            while (line < end && line - begin < 16 && (k.dirty[line / 64] >> line % 64 & 1))
                line++;
            if (line == begin)
                break;
            uint32_t *const w = prePassRoom(a, (line - begin) * 16 + 7);
            if (!w)
                return false;
            words::Done(a.cmd, words::PushConstants(w, g.copies + uint64_t(which) * PrePassShared::kKeptBytes, PrePassShared::kKeptBytes, begin * 64,
                                                    k.words + begin * 16, (line - begin) * 16));
            for (uint32_t done = begin; done < line; done++)
                k.dirty[done / 64] &= ~(1ull << done % 64);
        }
        return true;
    }

    static inline void prePassEmit(Deko3DCommandList *list, const PrePassDraw &d) {
        if (uint32_t *const w = ownRoom(list, 8)) [[likely]]
            words::Done(list->cmd, d.indexed ? words::DrawIndexed(w, d.prim, d.count, d.instances, d.first, d.base, d.firstInstance)
                                             : words::Draw(w, d.prim, d.count, d.instances, d.first, d.firstInstance));
        else if (d.indexed)
            dkCmdBufDrawIndexed(list->cmd, d.prim, d.count, d.instances, d.first, d.base, d.firstInstance);
        else
            dkCmdBufDraw(list->cmd, d.prim, d.count, d.instances, d.first, d.firstInstance);
    }

    // The bound pipeline's draw into the aside: the same vertex shader with the same streams, constants and rasterizer, but no pixel shader.
    // Each thing only where it is not what the aside's draw before had. 'counts': two reports round it. false: it cannot be drawn there.
    [[gnu::noinline]] static bool prePassJoin(Deko3DCommandList *cl, const PrePassDraw &d, uint16_t *counts) {
        PrePassShared &g = *g_prePass;
        Deko3DPrePass &s = *cl->prePass;
        const Deko3DGraphicsPipeline *const p = cl->graphicsPipeline;
        const DkShader *const shader = cl->boundShaders[0];
        const Deko3DShaderVariant *const v = Deko3DShaderVariant::of(shader);
        const uint32_t vertex = uint32_t(cl->boundVertex), bias = cl->boundGroups[7];
        const uint32_t ubo = uint32_t(p->uboSlots) & 0xFFFFu, ssbo = uint32_t(p->ssboSlots) & 0xFFFFu;
        if (!p->bindRoom || !v->bindCount || !vertex || vertex >= Deko3DStateLines || (bias ? bias >= Deko3DStateLines : !s.biasKnown) ||
            cl->viewportCount != 1 || cl->scissorSet == Deko3DCommandList::kScissorUnknown || (d.indexed && cl->boundRestart == 1) ||
            (ubo & ~cl->graphicsUbo.valid) || (ssbo & ~cl->graphicsSsbo.valid))
            return false;
        const uint32_t *const input = g_deko3dStateLines[vertex];
        const uint32_t attribs = input[0] & 0xFFu, buffers = input[0] >> 8 & 0xFFu;
        if (((1u << buffers) - 1) & ~cl->boundVtxValid)
            return false;
        if (s.placedBy != g.changes) [[unlikely]] {
            s.placedBy = g.changes;
            std::fill(std::begin(s.placed), std::end(s.placed), DkBufExtents{});
        }
        DkGpuAddr *const place = s.place;
        uint8_t *const which = s.which;
        PLUME_FEW_TURNS
        for (uint32_t m = ubo; m; m &= m - 1) {
            const uint32_t slot = uint32_t(__builtin_ctz(m));
            const DkBufExtents &e = cl->graphicsUbo.at[slot];
            if (uint32_t(e.addr != s.placed[slot].addr) | uint32_t(e.size != s.placed[slot].size) | uint32_t(s.strange != 0)) [[unlikely]] {
                s.placed[slot] = {};
                if (!g.Place(e, s.strange, place[slot], which[slot]))
                    return false;
                s.placed[slot] = e;
            }
        }
        if (!s.open)
            prePassOpen(cl);
        Deko3DCommandList &a = *s.aside;
        const DkCmdBuf cmd = a.cmd;
        if (a.seenCode != cl->seenCode) [[unlikely]] {  // shader code loaded since the cut: the view's own drop comes behind this
            a.seenCode = cl->seenCode;
            ownBarrier(&a, DkBarrier_None, DkInvalidateFlags_Shader);
        }
        PLUME_FEW_TURNS
        for (uint32_t m = ubo; m; m &= m - 1) {
            const uint32_t slot = uint32_t(__builtin_ctz(m));
            if (which[slot] == PrePassShared::kKept)
                continue;
            const uint32_t from = uint32_t(place[slot] - g.copies) % PrePassShared::kKeptBytes;
            if (!prePassConstants(a, which[slot], from, from + cl->graphicsUbo.at[slot].size))
                return false;
        }
        if (d.indexed && a.boundRestart != cl->boundRestart) [[unlikely]] {
            a.boundRestart = cl->boundRestart;
            dkCmdBufSetPrimitiveRestart(cmd, a.boundRestart != 0, a.boundRestart);
        }
        if (!bias && (!s.asideBiasKnown || a.boundGroups[7] || memcmp(s.asideBias, s.bias, sizeof(s.bias)))) [[unlikely]] {
            memcpy(s.asideBias, s.bias, sizeof(s.bias));
            s.asideBiasKnown = true;
            a.boundGroups[7] = 0;
            dkCmdBufSetDepthBias(cmd, s.bias[0], s.bias[1], s.bias[2]);
        }
        // The pipeline's words, 4 of the index buffer, 6 of each stream, 12 of the viewport, 3 of the scissor, 2 of the clip planes, 5 and 6 of each buffer.
        uint32_t *w = prePassRoom(a, p->bindRoom + 21 + 16 * 6 + 16 * 5 + 16 * 6);
        if (!w) [[unlikely]]
            return false;
        if (a.boundShaders[0] != shader) {
            a.boundShaders[0] = shader;
            w = words::Pieces(w, v->bindWords, v->bindCount);
        }
        const auto state = [&](uint32_t group, uint32_t number) {
            if (a.boundGroups[group] == number)
                return;
            a.boundGroups[group] = number;
            const uint32_t *const line = g_deko3dStateLines[number];
            w = words::Pieces(w, line + 1, line[0]);
        };
        state(0, p->groupNumber[0]);
        state(1, p->groupNumber[1]);
        if (!s.behind) [[likely]]
            state(5, p->groupNumber[5]);
        if (bias)
            state(7, bias);
        if (a.boundVertex != cl->boundVertex) {  // (as setPipeline)
            a.boundVertex = cl->boundVertex;
            w = words::VtxAttribs(w, input + 1, uint32_t(cl->boundVertex >> 32), attribs, std::max<uint32_t>(attribs, a.attribsSet));
            w = words::Pieces(w, input + 1 + attribs, input[0] >> 16);
            w = words::NoVtxBuffers(w, buffers, a.buffersSet);
            a.attribsSet = uint8_t(attribs);
            a.buffersSet = uint8_t(buffers);
        }
        if (d.indexed && (a.indexAddress != cl->indexAddress || a.boundIndexFormat != cl->boundIndexFormat)) {
            a.indexAddress = cl->indexAddress;
            a.boundIndexFormat = cl->boundIndexFormat;
            w = words::BindIdxBuffer(w, a.boundIndexFormat, a.indexAddress);
        }
        PLUME_FEW_TURNS
        for (uint32_t slot = 0; slot < buffers; slot++) {
            const DkBufExtents &from = cl->boundVtx[slot];
            DkBufExtents &to = a.boundVtx[slot];
            if ((a.boundVtxValid >> slot & 1u) && to.addr == from.addr && to.size == from.size)
                continue;
            to = from;
            a.boundVtxValid |= 1u << slot;
            w = words::BindVtxBuffer(w, slot, from.addr, from.size);
        }
        const DkViewport &view = cl->viewports[0];
        if (!a.viewportCount || a.viewportsFlipped != cl->viewportsFlipped || memcmp(&a.viewports[0], &view, sizeof(view))) {
            a.viewportCount = 1;
            a.viewportsFlipped = cl->viewportsFlipped;
            a.viewports[0] = view;
            w = words::SetViewport(w, 0, view.x, view.y, view.width, view.height, view.near, view.far, cl->viewportsFlipped & 1u);
        }
        if (a.scissorSet != cl->scissorSet) {
            a.scissorSet = cl->scissorSet;
            w[0] = words::Each(0x381, 2);
            w[1] = uint32_t(a.scissorSet);
            w[2] = uint32_t(a.scissorSet >> 32);
            w += 3;
        }
        if (a.boundUserClip != cl->boundUserClip) {  // (-1 only where nothing writes it)
            a.boundUserClip = cl->boundUserClip;
            w[0] = words::Each(0x544, 1);
            w[1] = uint32_t(a.boundUserClip);
            w += 2;
        }
        PLUME_FEW_TURNS
        for (uint32_t m = ubo; m; m &= m - 1) {
            const uint32_t slot = uint32_t(__builtin_ctz(m)), size = cl->graphicsUbo.at[slot].size;
            if (a.graphicsUbo.set(slot, place[slot], size))
                w = words::BindUniform(w, DkStage_Vertex, slot, place[slot], size);
        }
        PLUME_FEW_TURNS
        for (uint32_t m = ssbo; m; m &= m - 1) {
            const uint32_t slot = uint32_t(__builtin_ctz(m));
            const DkBufExtents &e = cl->graphicsSsbo.at[slot];
            if (a.graphicsSsbo.set(slot, e.addr, e.size))
                w = words::BindStorage(w, DkStage_Vertex, slot, &e);
        }
        words::Done(cmd, w);
        if (counts) [[unlikely]]
            counts[0] = g.Report(cmd);
        prePassEmit(&a, d);
        if (counts) [[unlikely]]
            counts[1] = g.Report(cmd);
        return true;
    }

    // Behind a view's draw that was given room in both (Deko3DOptions::prePassCheck): kept for the frame that reads the reports.
    [[gnu::noinline, gnu::cold]] static void prePassChecked(const Deko3DCommandList *cl, const PrePassDraw &d, const uint16_t (&at)[4]) {
        PrePassShared &g = *g_prePass;
        PrePassShared::Frame &f = g.frames[g.frame % PrePassShared::kFrames];
        if (!g.checks || f.checks >= PrePassShared::kChecks || std::max({at[0], at[1], at[2], at[3]}) == PrePassShared::kNone)
            return;
        PrePassShared::Check &c = g.checks[g.frame % PrePassShared::kFrames * PrePassShared::kChecks + f.checks++];
        std::copy(std::begin(at), std::end(at), c.at);
        c.behind = cl->prePass->behind;
        c.count = d.count;
        c.first = d.first;
        snprintf(c.name, sizeof(c.name), "%s", cl->graphicsPipeline->name.c_str());
    }

    // A draw into targets that are followed, instead of drawOther. false: it goes on as it would have.
    [[gnu::noinline]] static bool prePassDraw(Deko3DCommandList *cl, uint32_t next, const PrePassDraw &d) {
        using Group = Deko3DPrePassGroup;
        using Choice = Deko3DPrePassChoice;
        using Stats = Deko3DPrePassStats;
        constexpr uint16_t kNone = PrePassShared::kNone;
        PrePassShared &g = *g_prePass;
        Deko3DPrePass &s = *cl->prePass;
        // What only this draw is recorded with, a test that looks at each draw, marks in the stencil: no draw of a group.
        if (uint32_t(next != Deko3DCommandList::kNextPrePass) | uint32_t(cl->condNext != nullptr) | cl->depthMark | uint32_t(cl->markOver) |
            uint32_t(g_deko3dTrace) | g_deko3dAblate | uint32_t(g_census.lists > 0) | uint32_t(d.firstInstance == Deko3DCheckedDraw) |
            uint32_t(!g.Mine(cl)) | uint32_t(d.prim == DkPrimitive_Patches)) [[unlikely]] {  // fable2-nx: a patch draw's levels are set at it
            Deko3DCommandList::addStat(g_deko3dPrePass.turned[Stats::kOwnKind]);
            Deko3DPrePassEnd(*cl, Stats::kDraw);
            return false;
        }
        const Deko3DGraphicsPipeline *const p = cl->graphicsPipeline;
        uint32_t facts = p->preFacts | Deko3DShaderVariant::of(cl->boundShaders[0])->preFacts, covers = 0;
        if (const DkShader *const geometry = cl->boundShaders[1]) [[unlikely]]
            facts |= Deko3DShaderVariant::of(geometry)->preFacts;
        if (const DkShader *const pixel = cl->boundShaders[2]) {
            const Deko3DShaderVariant *const v = Deko3DShaderVariant::of(pixel);
            facts |= v->preFacts;
            covers = v->vsInputs;  // (a pixel program's: the channels it writes)
        }
        const uint32_t mask = p->preMask & cl->framebuffer->channels;
        covers &= mask;
        if (g.queryCount || Group::Outside(facts)) [[unlikely]] {
            Deko3DCommandList::addStat(g_deko3dPrePass.turned[g.queryCount ? Stats::kOwnKind : Stats::kMemory]);
            Deko3DPrePassEnd(*cl, g.queryCount ? Stats::kQuery : Stats::kDraw);
            prePassEmit(cl, d);
            return true;
        }
        if (s.group.Breaks(facts, covers) || (s.cut && s.sampleMask != cl->sampleMaskSet))
            Deko3DPrePassEnd(*cl, Stats::kColour);
        if (!s.group.MayJoin(facts, covers)) {
            Deko3DCommandList::addStat(g_deko3dPrePass.turned[!(facts & Group::kWrites)       ? Stats::kNoDepthWrite
                                                              : !(facts & Group::kEqualPasses) ? Stats::kNotEqual
                                                              : (facts & Group::kNotOpaque)    ? Stats::kBlends
                                                              : (facts & Group::kKills)        ? Stats::kKills
                                                              : (facts & Group::kNoJoin)       ? Stats::kNoJoin
                                                                                               : Stats::kChannels]);
            s.group.Add(facts, mask);
            prePassEmit(cl, d);
            return true;
        }
        // Its name: what it is drawn with that is the same in the next frame (no addresses: many games write their streams anew every frame).
        const Deko3DFramebuffer *const f = cl->framebuffer;
        const uint64_t programs = uint64_t(uintptr_t(cl->boundShaders[0])) ^ uint64_t(uintptr_t(cl->boundShaders[2])) << 24;
        const uint64_t indices = uint64_t(d.count) << 32 ^ uint64_t(d.first) << 8 ^ d.instances;
        Choice::Entry &e = g.choice.Find(Choice::Mix(programs ^ Choice::Mix(indices ^ uint64_t(uint32_t(d.base)) << 20) ^ uint64_t(f->width) << 48 ^ f->height), g.frame);
        const uint32_t number = uint32_t(&e - g.choice.at[0]);
        Deko3DCommandList::addStat(g_deko3dPrePass.asked);
        if (!(e.flags & Choice::kKnown))
            Deko3DCommandList::addStat(g_deko3dPrePass.unknown);
        const uint32_t view = uint32_t(f->serial) % PrePassShared::kViews;
        // The place is before the first draw of the group that is chosen, or that a chosen one will hide some of (as one did a few frames ago).
        if (!s.cut && ((e.flags & Choice::kIn) || ((e.flags & Choice::kLarge) && uint16_t(g.frame - g.chosenIn[view]) < 8)))
            prePassCut(cl);
        s.group.Add(facts, mask);
        const bool check = Deko3DGetOptions().prePassCheck;
        uint16_t reports[4] = {kNone, kNone, kNone, kNone};
        bool joined = false;
        if (e.flags & Choice::kIn) {
            g.chosenIn[view] = uint16_t(g.frame);
            const bool first = !s.open;
            joined = s.cut && prePassJoin(cl, d, check ? reports : nullptr);
            if (joined) {
                Deko3DPrePassStats &st = g_deko3dPrePass;
                if (first)
                    Deko3DCommandList::addStat(st.groups);
                Deko3DCommandList::addStat(st.draws);
                Deko3DCommandList::addStat(st.vertices, uint64_t(d.count) * d.instances);
                Deko3DCommandList::addStat(st.samples, e.samples);
                for (auto &gain : g.gain) {
                    if (!gain.depth || gain.depth == f->depthTexture) {
                        gain.depth = f->depthTexture;
                        gain.samples += e.samples;
                        break;
                    }
                }
            } else {
                Deko3DCommandList::addStat(g_deko3dPrePass.refused);
            }
        }
        if (s.start == kNone)
            s.start = g.Report(cl->cmd);
        PrePassShared::Frame &frame = g.frames[g.frame % PrePassShared::kFrames];
        const bool counted = frame.rows < PrePassShared::kRows && s.start != kNone && !(s.cut && s.behind) && g.choice.Due(e, g.frame);
        if (!(uint32_t(counted) | uint32_t(check & joined))) [[likely]] {
            prePassEmit(cl, d);
            return true;
        }
        reports[2] = g.Report(cl->cmd);
        prePassEmit(cl, d);
        reports[3] = g.Report(cl->cmd);
        if (counted && reports[3] != kNone) {
            e.flags |= Choice::kAsked;
            const uint64_t vertices = uint64_t(d.count) * d.instances;
            frame.row[frame.rows++] = {number, e.tag, s.start, reports[2], reports[3],
                                       Choice::Bar(Deko3DGetOptions().prePassLeast, uint32_t(std::min<uint64_t>(vertices, 1u << 30)))};
            Deko3DCommandList::addStat(g_deko3dPrePass.counted);
        }
        if (check && joined)
            prePassChecked(cl, d, reports);
        return true;
    }

    [[gnu::noinline, gnu::cold]] static void prePassCompare(const PrePassShared::Check &c, const volatile uint64_t *r) {
        if (!r[c.at[1] * 2 + 1] || !r[c.at[3] * 2 + 1])
            return;  // (not done)
        const uint64_t ahead = r[c.at[1] * 2] - r[c.at[0] * 2], here = r[c.at[3] * 2] - r[c.at[2] * 2];
        // In front: every sample the draw passes in the view, it passed there. Behind: none, the view's own depth of it is as near.
        const bool differs = c.behind ? ahead != 0 : here > ahead;
        Deko3DCommandList::addStat(g_deko3dPrePass.checked);
        if (!differs)
            return;
        Deko3DCommandList::addStat(g_deko3dPrePass.differ);
        static uint32_t logged = 0;
        if (logged++ < 24)
            logf("[renut] pre-pass check: samples differ: %llu %s, %llu in the view (%u indices from %u, pipeline %s)", (unsigned long long)ahead,
                 c.behind ? "behind the group (none may pass)" : "in front", (unsigned long long)here, c.count, c.first, c.name);
    }

    void Deko3DPrePassFrameEnds() {
        if (!g_prePass)
            return;
        PrePassShared &g = *g_prePass;
        const Deko3DTexture *held = nullptr;
        uint64_t most = kPrePassWorthHolding;
        for (auto &gain : g.gain) {
            if (gain.samples >= most) {
                most = gain.samples;
                held = gain.depth;
            }
            gain = {};
        }
        g_prePassHeld.store(held, std::memory_order_relaxed);
        if (!g.words)
            return;
        if (Deko3DGetOptions().prePassOn)
            Deko3DCommandList::addStat(g_deko3dPrePass.frames);
        g.frame++;
        g.reportAt = 0;
        // The frame that had these places before: four ago, and done (a renderer has fewer than that on their way).
        const uint32_t at = g.frame % PrePassShared::kFrames;
        PrePassShared::Frame &f = g.frames[at];
        const volatile uint64_t *const r = g.words + at * PrePassShared::kReports * 2;
        for (uint32_t i = 0; i < f.rows; i++) {
            const PrePassShared::Row &row = f.row[i];
            Deko3DPrePassChoice::Entry &e = g.choice.at[row.entry / Deko3DPrePassChoice::kWays][row.entry % Deko3DPrePassChoice::kWays];
            if (e.tag != row.tag)
                continue;  // (another draw has its place)
            e.flags &= uint8_t(~Deko3DPrePassChoice::kAsked);
            if (!r[row.to * 2 + 1])
                continue;  // (not done after all: asked again)
            const uint64_t from = r[row.from * 2];
            Deko3DPrePassChoice::Learn(e, r[row.to * 2] - from, from - r[row.start * 2], row.bar);
        }
        for (uint32_t i = 0; i < f.checks; i++)
            prePassCompare(g.checks[at * PrePassShared::kChecks + i], r);
        f.rows = f.checks = 0;
    }

    bool Deko3DPrePassHolds(const RenderFramebuffer *framebuffer) {
        const Deko3DTexture *const held = g_prePassHeld.load(std::memory_order_relaxed);
        return held && framebuffer && static_cast<const Deko3DFramebuffer *>(framebuffer)->depthTexture == held;
    }
