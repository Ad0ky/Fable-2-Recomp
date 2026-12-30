// From UnleashedRecomp-NX at b66f326 (GPL-3.0; NaGaa95's Switch port of hedge-dev's Unleashed Recompiled),
// tools/switch-localize.py (LOOP_REPLACEMENTS).
// Reference code of the natives library, not built: see natives/README.md. Port 2171 (2026-12-30). Sonic Unleashed (title
// 53450812, XDK 2.0.7776, title update 0.0.2.1).
//
// CRI Audio 3.25.00's linear resampler, 8315AC20 (221 words): its inner loop, 8315AE14 to 8315AE5F, in single precision. The rest of
// the function is a machine copy, made from your own game's code (tools/localize_native.py), and is not here. In the port this text
// stands in the copy in the loop's place; here it is a function over the values the loop takes and leaves.
//
// Every value is a single: the generated loop makes each result a single and a double again between two steps. Here each
// subtraction, addition and product is one single operation. That gives the same bits: the product of two singles is exact in
// double, and a sum of two singles rounded to double and then to single is the sum rounded once (53 >= 2 * 24 + 2), in every rounding
// mode. The multiply-add stays a double one, rounded to single.
//
// In this base:
//   - The port's PPC_LOAD_U32_D / PPC_STORE_U32_D (register, displacement) are REX_LOAD_U32 / REX_STORE_U32 of the sum. The output is
//     written with plain stores: mark its range once (banjo::hot::Card, or MarkStoreCardsAt of
//     sdk/include/rex/system/xmemory.h), 4 bytes a sample from the first r9 on.
//   - PPC_LOOP_BARRIER keeps the compiler from holding guest memory over a turn, as the generated code does. A native that
//     nobody else writes under can go without.
//   - Behind the loop the original has carry set and cr0 "equal" (the last count was 1).
//   - The base's tool has no such replacement of one loop in a copy: a native for the whole function, or a rule of its own.
//
// Tested by the port on a PC against the generated loop: 100,000 loops with 30 million samples, 0 differences. The same loop with a
// single-precision fused multiply-add differed 32 times, which is why it is a double one. Nobody counted its cycles, so the base's
// rule (at most 80 % of the machine copy's) is open. None of 17 other games' images has the function.
#pragma once

#include <bit>
#include <cstdint>

struct CriResamplerLoop
{
    // Taken and left.
    double phase;    // f31
    double current;  // f0: the newest input sample
    double previous; // f13: the one before
    uint64_t count;  // r8: output samples, at least 1; left as 0
    uint64_t output; // r9
    uint64_t index;  // r10: input samples taken
    uint64_t input;  // r11
    // Taken only.
    double one;      // f30: 1.0
    double step;     // f29
    uint32_t end;    // r7: input samples there are
    // Left only: the last sample's values.
    double oneMinusPhase; // f12
    double weighted;      // f11
    double sample;        // f10
};

inline void NativeCriResamplerLoop(CriResamplerLoop& s, uint8_t* base)
{
    float phase = float(s.phase);
    const float one = float(s.one);
    const float step = float(s.step);
    float current = float(s.current);
    float previous = float(s.previous);
    float oneMinusPhase, weighted, sample;
    uint64_t index = s.index;
    const uint32_t end = s.end;
    uint64_t input = s.input;
    uint64_t output = s.output;
    uint64_t count = s.count;
    for (;;)
    {
        if (!(phase < one))
        {
            while (uint32_t(index) < end)
            {
                phase = phase - one;
                index++;
                previous = current;
                current = std::bit_cast<float>(uint32_t(PPC_LOAD_U32_D(uint32_t(input), 0)));
                input += 4;
                if (phase < one)
                    break;
                PPC_LOOP_BARRIER();
            }
        }
        oneMinusPhase = one - phase;
        count--;
        weighted = current * phase;
        phase = phase + step;
        sample = float(__builtin_fma(double(oneMinusPhase), double(previous), double(weighted)));
        PPC_STORE_U32_D(uint32_t(output), 0, std::bit_cast<uint32_t>(sample));
        output += 4;
        if (uint32_t(count) == 0)
            break;
        PPC_LOOP_BARRIER();
    }
    s.count = count;
    s.output = output;
    s.index = index;
    s.input = input;
    s.phase = double(phase);
    s.current = double(current);
    s.previous = double(previous);
    s.oneMinusPhase = double(oneMinusPhase);
    s.weighted = double(weighted);
    s.sample = double(sample);
}
