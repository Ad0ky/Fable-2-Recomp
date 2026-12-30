// From UnleashedRecomp-NX at b66f326 (GPL-3.0; NaGaa95's Switch port of hedge-dev's Unleashed Recompiled),
// UnleashedRecomp/patches/native_hot_patches.cpp (its lines 803 to 948).
// Reference code of the natives library, not built: see natives/README.md. Port 2171 (2026-12-30). Sonic Unleashed (title
// 53450812, XDK 2.0.7776, title update 0.0.2.1).
//
// CRI Audio 3.25.00's search in the list of buffer handles, 83167518 (40 words) with its three helpers. Written by hand: where the
// alignment is a power of two the padding comes from a mask, in place of two divisions a node. r3 = the list (its head at 20), r4 =
// bytes wanted, r5 = the alignment -> r3 = the node, or 0.
//
// In this base: it reads guest memory and writes only the words of the frames below r1, and stores on the stack need no store card
// (whatever else you make it write does: MarkStoreCardsAt, sdk/include/rex/system/xmemory.h). The port's flat window means nothing
// here: PPC_LOAD_* and PPC_STORE_U32 are REX_LOAD_* and REX_STORE_U32, with (register, displacement) as their sum. It does its helpers'
// work itself: a match of the 40 words says nothing about yours, so compare them too (natives/README.md, "The callees").
//
// Checked by the port: its verify mode compares r3 to r10 and the frames' words with the generated function's, one call in 32, on the
// console (over 2 million calls of all its natives of rounds 11 to 13 together, 0 differences; its share of them is not recorded). Nobody
// counted its cycles, so the base's rule (at most 80 % of the machine copy's) is open. No other of 17 games' images has it.
#pragma once

#include <cstdint>

// SwitchNativeCriHandleSearch: 83167518, a search of the CRI sound library's list of buffer handles (CRI calls it
// through a pointer, the game thread among others). For each node it makes two checks through two helpers, and both
// call a third for the padding that aligns the end of the node's 28-byte header: an integer division, twice a node. Here
// the helpers are folded into the loop and the padding comes from a mask when the
// alignment is a power of two (the same value as the division's remainder: the header ends below 4 GB); any other
// case divides as the guest does. The back-chain words of the frames are written, and r4-r10 are rebuilt at the end
// as the last helper call left them (its quotient divided out only then).

// The padding helper (r3, r4) with r9 coming in as r9In: what it leaves in r3, r8, r9 and r10.
static void CriPadding(uint64_t r3In, uint64_t r4In, uint64_t r9In, uint64_t& r3, uint64_t& r8, uint64_t& r9, uint64_t& r10)
{
    uint64_t r11 = r4In;
    r10 = r3In + 28;
    if (int32_t(uint32_t(r11)) < 8)
        r11 = 8;
    r9 = (r9In & 0xFFFFFFFF00000000ull) | (uint32_t(r10) / uint32_t(r11));
    r8 = uint64_t(int64_t(int32_t(uint32_t(r9))) * int64_t(int32_t(uint32_t(r11))));
    r3 = r10 - r8;
    if (int32_t(uint32_t(r3)) != 0)
        r3 = r11 - r3;
}

// Just the padding (r3) of that helper, for an alignment argument of at most 0xFFFF.
static inline uint64_t CriPaddingOnly(uint64_t node, uint64_t align16)
{
    const uint64_t align = int32_t(uint32_t(align16)) < 8 ? 8 : align16;
    const uint64_t end = node + 28;
    const uint32_t a = uint32_t(align);
    if ((end >> 32) == 0 && (a & (a - 1)) == 0)
    {
        const uint64_t remainder = end & (a - 1);
        return remainder != 0 ? align - remainder : 0;
    }

    uint64_t r3, r8, r9, r10;
    CriPadding(node, align16, 0, r3, r8, r9, r10);
    return r3;
}

static void NativeCriHandleSearch(PPCContext& ctx, uint8_t* base)
{
    const uint32_t sp = ctx.r1.u32;
    PPC_STORE_U32(sp - 112, sp);

    const uint64_t r30 = ctx.r4.u64;
    const uint64_t r29 = ctx.r5.u64;
    const uint64_t align16 = uint32_t(r29) & 0xFFFF;
    uint64_t r31 = PPC_LOAD_U32_D(ctx.r3.u32, 20);

    // The last helper call: 1 = the first check, 2 = the second; its node and padding, and the first check's values.
    uint32_t last = 0;
    uint64_t lastNode = 0, lastPadding = 0;
    uint64_t firstR4 = 0, firstR5 = 0, firstR8 = 0, firstR10 = 0;
    uint64_t secondR6 = 0;
    bool found = false;

    while (true)
    {
        if (PPC_LOAD_U8_D(uint32_t(r31), 12) == 0)
        {
            // The first check (r31, r30, r29): r3 = 1 unless the padded header end passes the buffer.
            const uint64_t padding = CriPaddingOnly(r31, align16);
            const uint64_t r8 = PPC_LOAD_U16_D(uint32_t(r31), 16);
            const uint64_t r11 = PPC_LOAD_U16_D(uint32_t(r31), 14);
            const uint64_t r9 = uint32_t(padding) & 0xFFFF;
            const uint64_t r10 = PPC_LOAD_U32_D(uint32_t(r31), 8);
            const uint64_t r5 = r9 + r30;
            const uint64_t r4 = (r8 + r11) + r10;
            last = 1;
            lastNode = r31;
            lastPadding = padding;
            firstR4 = r4;
            firstR5 = r5;
            firstR8 = r8;
            firstR10 = r10;

            if (!(int32_t(uint32_t(r5)) > int32_t(uint32_t(r4))))
            {
                const uint32_t state = PPC_LOAD_U8_D(uint32_t(r31), 13);
                if (state == 0 || state == 2)
                {
                    found = true;
                    break;
                }
            }

            // Not a free one: is it the owner's?
            const uint64_t owner = PPC_LOAD_U32_D(uint32_t(r31), 8);
            if (int32_t(uint32_t(owner)) == int32_t(uint32_t(r30)))
            {
                // The second check (r31, r29): r3 = 1 when the padding equals the halfword at 14. Its padding call
                // gets the same node and alignment as the first check's, so the same padding.
                const uint64_t r6 = PPC_LOAD_U16_D(uint32_t(r31), 14);
                last = 2;
                secondR6 = r6;
                if (uint32_t((uint32_t(padding) & 0xFFFF) - r6) == 0)
                {
                    if (PPC_LOAD_U8_D(uint32_t(r31), 13) == 2)
                    {
                        found = true;
                        break;
                    }
                }
            }
        }

        // The next node.
        r31 = PPC_LOAD_U32_D(uint32_t(r31), 0);
        if (uint32_t(r31) == 0)
            break;
    }

    if (last != 0)
    {
        // The helpers' frame, 96 bytes, below this function's.
        PPC_STORE_U32(sp - 112 - 96, sp - 112);
    }

    if (last == 1)
    {
        ctx.r4.u64 = firstR4;
        ctx.r5.u64 = firstR5;
        ctx.r6.u64 = lastNode;
        ctx.r7.u64 = r30;
        ctx.r8.u64 = firstR8;
        ctx.r9.u64 = uint32_t(lastPadding) & 0xFFFF;
        ctx.r10.u64 = firstR10;
    }
    else if (last == 2)
    {
        // The second check after the first in the same pass, which left r9 = padding & 0xFFFF.
        uint64_t r3, r8, r9, r10;
        CriPadding(lastNode, align16, uint32_t(lastPadding) & 0xFFFF, r3, r8, r9, r10);
        const uint64_t r5 = uint32_t(r3) & 0xFFFF;
        ctx.r4.u64 = r5 - secondR6;
        ctx.r5.u64 = r5;
        ctx.r6.u64 = secondR6;
        ctx.r7.u64 = lastNode;
        ctx.r8.u64 = r8;
        ctx.r9.u64 = r9;
        ctx.r10.u64 = r10;
    }

    ctx.r3.u64 = found ? r31 : 0;
}
