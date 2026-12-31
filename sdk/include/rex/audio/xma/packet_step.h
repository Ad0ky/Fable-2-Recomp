/**
 * @file    rex/audio/xma/packet_step.h
 * @brief   Port 2392 (lego-lord-of-the-rings-nx, g-brrzzn, its problem 6; legomovie-nx, 16bryxn, took it over): the next packet of a
 *          stream that a frame starts in. Several contexts can share one input buffer, each with packets of its own; a packet's skip
 *          count says how many of the others' lie before the stream's next one. A packet without a frame start (the end of a long
 *          frame) has it too, and the search went on to the next packet in the buffer, another stream's: the context decoded that,
 *          gave the buffer up early, and the game that refills it when all its contexts are done waited for ever (LEGO The Lord of the
 *          Rings: the music stopped, and with it the cutscene, which follows the sound's clock).
 *          Tested by tools/tests/xma_packet_step_test.cpp.
 */
#pragma once

#include <cstdint>

#include <rex/audio/xma/helpers.h>

namespace rex::audio::xma {

// The packets from one of a stream to its next. 0xFF: no skip count (no frame starts in the packet), the one behind it.
inline uint32_t PacketsToNext(const uint8_t* packet) {
  const uint8_t skip = GetPacketSkipCount(packet);
  return skip == 0xFF ? 1u : uint32_t(skip) + 1u;
}

struct FrameStart {
  uint32_t bit;    // from the buffer's begin; UINT32_MAX: none in this buffer
  uint32_t carry;  // then: the stream's next packet, from the next buffer's begin
};

// The first packet from 'packet' on that a frame starts in. by_skip false: every packet in turn, and the next buffer from its
// begin, as before the port.
inline FrameStart NextFrameStart(const uint8_t* buffer, uint32_t packet, uint32_t packets, bool by_skip) {
  constexpr uint32_t kPacketBytes = 2048, kPacketBits = kPacketBytes * 8;
  while (packet < packets) {
    const uint8_t* const p = buffer + size_t(packet) * kPacketBytes;
    // The offset has the packet's 32-bit header in it. Compared with the packet's size, not its payload's: a frame can start in
    // the last bits and go on in the stream's next packet (Decode handles that split header).
    const uint32_t first = GetPacketFrameOffset(p);
    if (first < kPacketBits) return {packet * kPacketBits + first, 0};
    packet += by_skip ? PacketsToNext(p) : 1u;
  }
  return {UINT32_MAX, by_skip ? packet - packets : 0u};
}

}  // namespace rex::audio::xma
