// Port 2592 (brazuca-nx, xsaja, 2026-12-28): the console's utility partition (a game's cache: drive) written from memory by a thread of
// its own, so that a card that stops answering does not stop the game. rex/filesystem/write_behind_queue.h has the rules;
// HostPathDevice::WritesFromMemory names the devices it is for. Only what may be lost when the console is switched off: never saves.
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>

#include <rex/filesystem.h>

namespace rex::filesystem {

// cache_write_behind_mb is not 0.
bool WriteBehindOn();
// The handle to use for a file of such a device just opened (the same one with the key at 0).
std::unique_ptr<FileHandle> WrapWriteBehind(const std::filesystem::path& path, std::unique_ptr<FileHandle> handle);
// The file is about to be emptied: what waits in memory goes.
void DiscardWriteBehind(const std::filesystem::path& path);
// The file, or everything below the folder, is about to be renamed (keep: what waits is written first) or deleted.
void RetireWriteBehind(const std::filesystem::path& path, bool keep);
// Whether the file's size is known better in memory than on the card, and where what memory holds of it ends.
bool WriteBehindKnows(const std::filesystem::path& path, uint64_t* end);
// The program ends: what waits goes to the card, for at most `timeout`. False: not all of it.
bool FinishWriteBehind(std::chrono::milliseconds timeout);

}  // namespace rex::filesystem
