// From UnleashedRecomp-NX at b66f326 (GPL-3.0; NaGaa95's Switch port of hedge-dev's Unleashed Recompiled),
// UnleashedRecomp/misc_impl.cpp (its lines 191 to 275).
// Reference code of the natives library, not built: see natives/README.md. Port 2171 (2026-12-30). Sonic Unleashed (title
// 53450812, XDK 2.0.7776, title update 0.0.2.1).
//
// The port's hook of XMemDecompress (831CE0D0), as an example of how lzx_switch.cpp is called and checked; the comments that
// begin with "Base:" were added here. PPC_LOAD_U32 and PPC_STORE_U32 are the base's REX_LOAD_U32 and REX_STORE_U32 (which mark no
// card by themselves), PPC_FUNC(sub_X) stands for a hook or a native, __imp__sub_X for the original, WriteLog for the port's log.

#include "switch_lzx.h"

// [Switch] SwitchNativeDecompress, SwitchVerifyNativeDecompress (set in main()). XMemDecompress(context,
// destination, pDestinationSize, source, sourceSize), the XDK's LZX decoder the game's loader threads spend
// most of their time in while a stage loads or streams: native code (lzx_switch.cpp) for LZX contexts
// without the streaming flag (magic, codec 1 and flags at 0, 4 and 8, window size at 24), which the guest
// resets on every call. The guest's result for such a call is the decoded frames at the destination, their
// total size at pDestinationSize and S_OK; the native decoder writes the same or gives up, and the guest
// decoder then runs instead. Verifying, the guest decoder always runs and each native result is compared
// with it ("[lzx]" lines in stderr.log).
bool g_nativeDecompress = false;
bool g_verifyNativeDecompress = false;

namespace
{
    std::atomic<uint32_t> g_decompressCalls;
    std::atomic<uint32_t> g_decompressNative;
    std::atomic<uint32_t> g_decompressMismatches;
    std::atomic<uint64_t> g_decompressBytes;
    std::atomic<uint64_t> g_decompressNanoseconds;
}

PPC_FUNC_IMPL(__imp__sub_831CE0D0);
PPC_FUNC(sub_831CE0D0)
{
    const uint32_t context = ctx.r3.u32;
    const uint32_t destination = ctx.r4.u32;
    const uint32_t destinationSize = ctx.r5.u32;
    const uint32_t source = ctx.r6.u32;
    const uint32_t sourceSize = ctx.r7.u32;
    const auto start = std::chrono::steady_clock::now();

    // Decoded straight into the destination, where the guest writes; when the native decoder gives up, the
    // guest's decoder writes it again. Verifying, the hash of the native output is compared with the guest's
    // output decoded over it.
    bool native = false;
    uint32_t nativeSize = 0;
    if ((g_nativeDecompress || g_verifyNativeDecompress) && context != 0 && PPC_LOAD_U32(context) == 0x76C3F251 &&
        PPC_LOAD_U32(context + 4) == 1 && (PPC_LOAD_U32(context + 8) & 1) == 0)
    {
        // Base: Raw(base, address) for the two pointers.
        native = os::switch_lzx::Decompress(base + source, sourceSize, PPC_LOAD_U32(context + 24), base + destination, nativeSize);
    }

    // Base: mark the cards here: nativeSize bytes at the destination, and the word at destinationSize where it is stored below;
    // after a refusal, the destination as far as the decoder came.

    uint32_t decoded;
    if (native && !g_verifyNativeDecompress)
    {
        PPC_STORE_U32(destinationSize, nativeSize);
        ctx.r3.u64 = 0; // S_OK
        decoded = nativeSize;
    }
    else
    {
        const uint64_t nativeHash = native ? XXH3_64bits(base + destination, nativeSize) : 0;
        __imp__sub_831CE0D0(ctx, base);
        decoded = PPC_LOAD_U32(destinationSize);

        if (native && (decoded != nativeSize || ctx.r3.u32 != 0 || XXH3_64bits(base + destination, decoded) != nativeHash))
        {
            const uint32_t mismatches = ++g_decompressMismatches;
            if (mismatches <= 20)
            {
                char line[256];
                const int length = snprintf(line, sizeof(line), "[lzx] MISMATCH #%u: %u compressed bytes, game %u bytes (result 0x%08X), "
                    "native %u bytes\n", mismatches, sourceSize, decoded, ctx.r3.u32, nativeSize);
                os::switch_cpu_profiler::WriteLog(line, size_t(std::max(length, 0)));
            }
        }
    }

    const uint64_t nanoseconds = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
    const uint32_t calls = ++g_decompressCalls;
    const uint32_t nativeCalls = native ? ++g_decompressNative : g_decompressNative.load();
    const uint64_t bytes = (g_decompressBytes += decoded);
    const uint64_t totalNanoseconds = (g_decompressNanoseconds += nanoseconds);

    // A line now and then, from the loader thread (the writes are rare, and WriteLog is one write).
    if ((calls % 64) == 0)
    {
        char line[256];
        const int length = snprintf(line, sizeof(line), "[lzx] %u XMemDecompress calls, %u decoded natively%s, %.1f MB out in %.0f ms "
            "(%.1f MB/s)%s\n", calls, nativeCalls, g_verifyNativeDecompress ? " and compared with the game's decoder" : "",
            double(bytes) / 1e6, double(totalNanoseconds) / 1e6, totalNanoseconds != 0 ? double(bytes) / 1e6 / (double(totalNanoseconds) / 1e9) : 0.0,
            g_verifyNativeDecompress ? (g_decompressMismatches.load() == 0 ? ", all identical" : ", MISMATCHES") : "");
        os::switch_cpu_profiler::WriteLog(line, size_t(std::max(length, 0)));
    }
}
