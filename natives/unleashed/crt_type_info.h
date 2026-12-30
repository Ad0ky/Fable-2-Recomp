// From UnleashedRecomp-NX at b66f326 (GPL-3.0; NaGaa95's Switch port of hedge-dev's Unleashed Recompiled),
// UnleashedRecomp/misc_impl.cpp (its lines 70 to 155), patches/message_dispatch.cpp (486 to 545) and message_dispatch.h.
// Reference code of the natives library, not built: see natives/README.md. Port 2171 (2026-12-30). Sonic Unleashed (title
// 53450812, XDK 2.0.7776, title update 0.0.2.1).
//
// The C++ runtime's type_info::operator==, 831B0AB8 (14 words), and typeid (__RTtypeid), 831B2438 (47 words). Written by hand. Two type
// descriptors of the image with different addresses are two different types, so no string is compared; at the start the port reads all
// 8,368 descriptors and checks that no name comes twice, or the shortcut stays off. The sister of port 1863 (dynamic_cast,
// tools/cast_sites.py), which passes typeid by.
//
// In this base:
//   - It writes no guest memory: no store cards (what does write needs MarkStoreCardsAt, sdk/include/rex/system/xmemory.h). The port's
//     flat window: base + address reads the names; the image is flat here too.
//   - TypeInfoVftable is an address of this game's image: give yours. PPC_IMAGE_BASE and PPC_IMAGE_SIZE are the generated tree's
//     REX_IMAGE_BASE and REX_IMAGE_SIZE, ByteSwap is __builtin_bswap32.
//   - A null object, or a class without a type descriptor, goes to the original, which throws. A native returns false there.
//   - Both set r3 alone. The original also leaves other volatile registers: look at what the callers read.
//
// The port checked the names, not the calls: it has no count of compared calls for the two. They were 0.7 % of the game thread's
// samples, and 0.4 % more in their strcmp; the game calls them at 2,916 and 2,493 places. Nobody counted their cycles, so the base's rule
// (at most 80 % of the machine copy's) is open. Of 17 other games Sonic & All-Stars Racing Transformed has the comparison (82C95128),
// and nothing there calls it directly.
#pragma once

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string_view>
#include <unordered_set>
#include <vector>

// [Switch] The executable image's type descriptors (MSVC TypeDescriptor: the type_info vftable, a spare word, then
// the decorated name), found at startup by BuildImageTypeDescriptors. Their names are checked to be all
// different, and a type descriptor's name never changes, so two different ones never compare equal.
struct ImageTypeDescriptors
{
    const uint8_t* bits = nullptr; // one bit per 4 bytes from first
    uint32_t first = 0;
    uint32_t span = 0;             // 0 until the set is built and verified
};

inline ImageTypeDescriptors g_imageTypeDescriptors;

inline bool IsImageTypeDescriptor(uint32_t address)
{
    const uint32_t offset = address - g_imageTypeDescriptors.first;
    return offset < g_imageTypeDescriptors.span && (offset & 3) == 0 &&
        ((g_imageTypeDescriptors.bits[offset >> 5] >> ((offset >> 2) & 7)) & 1) != 0;
}

// SwitchExactTypeInfoSet: type_info== answers 0 for two different image type descriptors. On only after
// BuildImageTypeDescriptors said true.
inline bool g_exactTypeInfoSet = false;

constexpr uint32_t TypeInfoVftable = 0x8219D83C;     // type_info's vftable: the first word of every descriptor

// The descriptors: 4-byte aligned words of the image equal to type_info's vftable, followed by a spare word
// and a '.'-prefixed printable name. False finds cannot make a comparison wrong: only a type_info the game
// passes is looked up, and an address it passes as one is one. A name found twice turns everything off.
inline bool BuildImageTypeDescriptors(uint8_t* base, uint32_t& count)
{
    std::vector<uint32_t> found;
    std::unordered_set<std::string_view> names;
    const uint8_t* image = base + PPC_IMAGE_BASE;
    const uint32_t end = uint32_t(PPC_IMAGE_SIZE) - 8;
    for (uint32_t offset = 0; offset < end; offset += 4)
    {
        uint32_t word;
        memcpy(&word, image + offset, sizeof(word));
        if (ByteSwap(word) != TypeInfoVftable)
            continue;

        const char* name = reinterpret_cast<const char*>(image + offset + 8);
        const uint32_t room = uint32_t(PPC_IMAGE_SIZE) - (offset + 8);
        if (name[0] != '.')
            continue;

        uint32_t length = 1;
        while (length < room && length < 4096 && name[length] >= 0x20 && name[length] <= 0x7E)
            length++;

        if (length >= room || length >= 4096 || name[length] != '\0' || length < 2)
            continue;

        if (!names.emplace(name, length).second)
        {
            fprintf(stderr, "[dispatch] type descriptor name %s found twice; exact type comparisons stay off.\n", name);
            return false;
        }

        found.push_back(uint32_t(PPC_IMAGE_BASE) + offset);
    }

    if (found.size() < 64)
        return false;

    const uint32_t first = found.front();
    const uint32_t span = found.back() - first + 4;
    auto* bits = new uint8_t[(span >> 5) + 1]();
    for (uint32_t address : found)
    {
        const uint32_t offset = address - first;
        bits[offset >> 5] |= uint8_t(1u << ((offset >> 2) & 7));
    }

    g_imageTypeDescriptors.bits = bits;
    g_imageTypeDescriptors.first = first;
    g_imageTypeDescriptors.span = span;
    count = uint32_t(found.size());
    return true;
}

static bool g_nativeRtti = false; // SwitchNativeRtti

// type_info::operator== (MSVC CRT): the decorated names, from offset 9 of each type_info (after the '.'),
// compared byte by byte up to the end of the second; 1 when they are the same string.
// Round 8: the type_infos of the executable's image (all of the game's: MSVC places them with the vftables)
// never change, so the results for pairs of those are remembered: the message handlers compare the same few
// pairs over and over. The same object is the same name.
// Round 9: one table for every thread, without the thread-local lookup (a call per access with -mtp=soft) and
// four times larger. Each entry is one 64-bit word, written and read whole: the pair (the second type_info's
// address, 4-byte aligned, carries the result in bit 0), so a reader sees a whole entry or none.
static std::atomic<uint64_t> g_typeInfoComparisons[1024];

static uint32_t TypeInfoEqual(uint8_t* base, uint32_t a, uint32_t b)
{
    if (a == b)
        return 1;

    // SwitchExactTypeInfoSet: two different type descriptors of the image
    // have different names (checked at startup), so they are never equal.
    if (g_exactTypeInfoSet && IsImageTypeDescriptor(a) && IsImageTypeDescriptor(b))
        return 0;

    auto inImage = [](uint32_t address)
        {
            return address >= PPC_IMAGE_BASE && address - PPC_IMAGE_BASE < PPC_IMAGE_SIZE - 256;
        };

    const bool cacheable = inImage(a) && inImage(b) && ((a | b) & 3) == 0;
    const uint64_t key = (uint64_t(a) << 32) | b;
    std::atomic<uint64_t>& slot = g_typeInfoComparisons[((a * 0x9E3779B1u) ^ (b * 0x85EBCA77u)) >> 22];
    if (cacheable)
    {
        const uint64_t entry = slot.load(std::memory_order_relaxed);
        if ((entry & ~uint64_t(1)) == key)
            return uint32_t(entry & 1);
    }

    const char* first = reinterpret_cast<const char*>(base + uint32_t(a + 9));
    const char* second = reinterpret_cast<const char*>(base + uint32_t(b + 9));
    const uint32_t equal = strcmp(first, second) == 0 ? 1 : 0;
    if (cacheable)
        slot.store(key | equal, std::memory_order_relaxed);
    return equal;
}

PPC_FUNC_IMPL(__imp__sub_831B0AB8);
PPC_FUNC(sub_831B0AB8)
{
    if (!g_nativeRtti)
    {
        __imp__sub_831B0AB8(ctx, base);
        return;
    }

    const uint32_t equal = TypeInfoEqual(base, ctx.r3.u32, ctx.r4.u32);
    ctx.r3.u64 = equal;
}

// __RTtypeid (MSVC CRT): the type descriptor of the complete object r3 points to, from its vftable's complete
// object locator (offset 12). A null object or a locator without one throws: the recompiled code does that.
PPC_FUNC_IMPL(__imp__sub_831B2438);
PPC_FUNC(sub_831B2438)
{
    if (g_nativeRtti && ctx.r3.u32 != 0)
    {
        const uint32_t locator = PPC_LOAD_U32(PPC_LOAD_U32(ctx.r3.u32) - 4);
        const uint32_t typeDescriptor = PPC_LOAD_U32(locator + 12);
        if (typeDescriptor != 0)
        {
            ctx.r3.u64 = typeDescriptor;
            return;
        }
    }

    __imp__sub_831B2438(ctx, base);
}
