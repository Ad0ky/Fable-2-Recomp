// fable2-nx (2027-01-01, fable2_scene_twins, A/B 100101): the second draw of each thing of a scene left out by the GPU where the first passed no
// sample. The rules and why it is exact: plume_deko3d_scene_twins_rules.h. Included by plume_deko3d_commands.cpp inside namespace plume, in front
// of its draws. Used by the thread that records the lists alone, in their order.

    static Deko3DSceneTwins g_twins;
    static DkMemBlock g_twinsBlock = nullptr;   // the counts: neither the CPU nor the GPU caches them
    static DkMemBlock g_twinsChecks = nullptr;  // fable2_scene_twins_check: the picture's draws' own counts
    static bool g_twinsFailed = false;
    static std::atomic<bool> g_twinsCheck{false};
    static const Deko3DCommandList *g_twinsList = nullptr;  // where and behind which draw the last count was taken
    static uint64_t g_twinsDraws = 0;
    static std::atomic<uint64_t> g_twinsStats[Deko3DSceneTwinStats::kCount] = {};
    static uint32_t g_twinsPictures[Deko3DSceneTwins::kScenes] = {};  // the check: the draws counted in each row, and the counts each goes by
    static uint16_t g_twinsFirst[Deko3DSceneTwins::kScenes][Deko3DSceneTwins::kMax];

    static void countTwins(Deko3DSceneTwinStats::Kind kind, uint64_t n = 1) {
        g_twinsStats[kind].store(g_twinsStats[kind].load(std::memory_order_relaxed) + n, std::memory_order_relaxed);
    }
    void Deko3DSceneTwinsStats(Deko3DSceneTwinStats &to) {
        for (uint32_t k = 0; k < Deko3DSceneTwinStats::kCount; k++)
            to.n[k] = g_twinsStats[k].load(std::memory_order_relaxed);
    }
    void Deko3DSetSceneTwinsCheck(bool on) { g_twinsCheck.store(on, std::memory_order_relaxed); }

    static constexpr uint32_t TwinsBytes = Deko3DSceneTwins::kScenes * Deko3DSceneTwins::kCounts * Deko3DSceneTwins::kCountBytes;
    static constexpr uint32_t TwinsCheckBytes = 32;  // (each of the picture's draws: its counts before and behind it)
    static volatile uint64_t *twinsAt(DkMemBlock block, uint32_t at) {
        return reinterpret_cast<volatile uint64_t *>(static_cast<uint8_t *>(dkMemBlockGetCpuAddr(block)) + at);
    }
    static uint32_t twinsCheckAt(uint32_t row, uint32_t draw) { return (row * Deko3DSceneTwins::kMax + draw) * TwinsCheckBytes; }

    [[gnu::noinline, gnu::cold]] static bool twinsRoom(Deko3DCommandList *cl) {
        if (g_twinsFailed)
            return false;
        g_twinsBlock = cl->device->makeBlock(TwinsBytes, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuUncached, "counts of a scene");
        if (g_twinsBlock)
            Deko3DSceneTwins::unwritten(twinsAt(g_twinsBlock, 0), Deko3DSceneTwins::kScenes * Deko3DSceneTwins::kCounts);
        if (g_twinsBlock && g_twinsCheck.load(std::memory_order_relaxed))
            g_twinsChecks = cl->device->makeBlock(Deko3DSceneTwins::kScenes * Deko3DSceneTwins::kMax * TwinsCheckBytes,
                                                  DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuUncached, "counts of a scene, checked");
        g_twinsFailed = !g_twinsBlock;
        return !g_twinsFailed;
    }

    // A new scene: what the GPU made of the one that had its row (the check), and the row's places as before it.
    [[gnu::noinline]] static void twinsBegin() {
        Deko3DSceneTwins &t = g_twins;
        const uint32_t counts = std::exchange(t.used[t.row], 0u), pictures = std::exchange(g_twinsPictures[t.row], 0u);
        volatile uint64_t *const v = twinsAt(g_twinsBlock, t.place(0));
        for (uint32_t k = 0; k < pictures; k++) {
            const volatile uint64_t *const c = twinsAt(g_twinsChecks, twinsCheckAt(t.row, k));
            const uint32_t first = g_twinsFirst[t.row][k];
            const bool nothing = v[2 * first] == v[2 * first + 2];
            countTwins(Deko3DSceneTwinStats::kChecked);
            countTwins(Deko3DSceneTwinStats::kNothing, nothing);
            countTwins(Deko3DSceneTwinStats::kWrong, nothing && c[0] != c[2]);
        }
        static uint32_t scenes = 0;
        if (counts > 1 && ++scenes % 64 == 0) {
            uint32_t empty = 0;
            uint64_t before = v[0];
            for (uint32_t k = 1; k < counts; k++) {
                const uint64_t now = v[2 * k];
                empty += now == before;
                before = now;
            }
            countTwins(Deko3DSceneTwinStats::kLooked, counts - 1);
            countTwins(Deko3DSceneTwinStats::kEmpty, empty);
        }
        Deko3DSceneTwins::unwritten(v, counts);
        countTwins(Deko3DSceneTwinStats::kScenes);
        g_twinsList = nullptr;
    }

    // The next draw is one of such a scene's (Deko3DSceneTwins::Tag).
    void Deko3DNextDrawTwin(RenderCommandList *commandList, uint32_t tag) {
        Deko3DCommandList *const cl = static_cast<Deko3DCommandList *>(commandList);
        // (A draw of which something else is said already, a list that keeps its draws, a diagnostic that changes them: as ever.)
        if (!cl || !tag || cl->nextDraw != Deko3DCommandList::kNextPlain || cl->restDraw != Deko3DCommandList::kNextPlain || cl->condNext || g_deko3dAblate)
            return;
        if (!g_twinsBlock && !twinsRoom(cl)) [[unlikely]]
            return;
        if (tag & Deko3DSceneTwins::kPicture) {
            if (g_twins.picture(tag) < 0) {
                countTwins(Deko3DSceneTwinStats::kAlone);
                return;
            }
            if (!g_twins.waited) {
                // Before the first that is asked: idle, the GPU has written the counts when it reads them. (The copy of the depth and the shadow
                // mask lie between the two times, and wait for the first one's draws themselves.)
                g_twins.waited = true;
                cl->flushBarriers();
                cl->emitBarrier(DkBarrier_Primitives, 0);
            }
        } else if (g_twins.begin(tag)) {
            twinsBegin();
        }
        cl->nextTwin = tag;
        cl->nextDraw = Deko3DCommandList::kNextTwin;
        cl->drawNews = Deko3DCommandList::kDrawNews;  // port 1663
    }

    // That draw. 'draw' makes it by deko3d's call, 'write' (at most 8 words) in place.
    template <class Draw, class Write> [[gnu::noinline]] static void drawTwin(Deko3DCommandList *cl, Draw &&draw, Write &&write) {
        const uint32_t tag = cl->nextTwin;
        const DkGpuAddr counts = dkMemBlockGetGpuAddr(g_twinsBlock);
        if (!(tag & Deko3DSceneTwins::kPicture)) {
            bool take = true;
            const int32_t first = g_twins.depth(tag, g_twinsList == cl && g_twinsDraws + 1 == cl->statDraws, take);
            if (first < 0) {
                draw();
                return countTwins(Deko3DSceneTwinStats::kParts);
            }
            if (take)
                dkCmdBufReportCounter(cl->cmd, DkCounter_SamplesPassed, counts + g_twins.place(uint32_t(first)));
            draw();
            dkCmdBufReportCounter(cl->cmd, DkCounter_SamplesPassed, counts + g_twins.place(uint32_t(first) + 1));
            g_twinsList = cl;
            g_twinsDraws = cl->statDraws;
            return countTwins(Deko3DSceneTwinStats::kDepth);
        }
        const int32_t first = g_twins.picture(tag);
        if (first < 0)
            return draw();
        countTwins(Deko3DSceneTwinStats::kPicture);
        if (g_twinsChecks) [[unlikely]] {  // drawn whatever the counts say, and counted itself
            uint32_t &k = g_twinsPictures[g_twins.row];
            if (k >= Deko3DSceneTwins::kMax)
                return draw();
            const DkGpuAddr own = dkMemBlockGetGpuAddr(g_twinsChecks) + twinsCheckAt(g_twins.row, k);
            g_twinsFirst[g_twins.row][k++] = uint16_t(first);
            dkCmdBufReportCounter(cl->cmd, DkCounter_SamplesPassed, own);
            draw();
            return dkCmdBufReportCounter(cl->cmd, DkCounter_SamplesPassed, own + 16);
        }
        // The condition holds for this draw alone: on and off in one piece with it.
        if (uint32_t *w = ownRoom(cl, 4 + 8 + 1)) [[likely]] {
            w = words::DrawIfDiffer(w, counts + g_twins.place(uint32_t(first)));
            w = write(w);
            return words::Done(cl->cmd, words::DrawAlways(w));
        }
        draw();
    }
