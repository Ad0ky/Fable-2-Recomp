/**
 * @file    rex/system/guest_words.h
 * @brief   Port 2395 (lego-lord-of-the-rings-nx, g-brrzzn, 2026-12-18): the guest's words around an address, for the log before a
 *          stop: four before it and twelve from it, the one it points at in brackets. Its console run stopped on a call to 0 out of a list
 *          walk, and the registers alone could not say what the list's node held. Tested by tools/tests/guest_words_test.cpp.
 */
#pragma once

#include <cstdint>
#include <string>

namespace rex::system {

// readable(address): the word there may be read. read(address): the word. Empty: none of them can be read (a number, no pointer).
template <typename Readable, typename Read>
std::string GuestWordsAround(uint32_t address, Readable&& readable, Read&& read) {
  static constexpr char kHex[] = "0123456789ABCDEF";
  const uint32_t at = address & ~3u;
  std::string words;
  bool any = false;
  for (int32_t i = -4; i < 12; ++i) {
    const int64_t a = int64_t(at) + 4 * i;
    char text[12] = " ????????";
    // (the first 64 KB are never a pointer's, nor is a word past the address space's end)
    if (a >= 0x10000 && a <= 0xFFFFFFFCll && readable(uint32_t(a))) {
      const uint32_t v = read(uint32_t(a));
      for (int k = 0; k < 8; ++k) text[1 + k] = kHex[v >> (28 - 4 * k) & 15];
      any = true;
    }
    if (i == 0) {
      words += " [";
      words += text + 1;
      words += ']';
    } else {
      words += text;
    }
  }
  return any ? words : std::string();
}

}  // namespace rex::system
