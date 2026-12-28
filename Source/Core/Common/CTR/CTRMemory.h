// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>
#include <cstdlib>
#include <span>
#include <vector>

namespace Common::CTR
{
// Allocates `size` bytes (rounded up to whole pages) of zeroed memory straight from the kernel's
// pool of free application memory, bypassing newlib's heap, or falls back to the heap. Meant for
// big, long-lived blocks such as emulated RAM. Returns nullptr on failure.
void* AllocateLargeBlock(std::size_t size);

// Frees a block from AllocateLargeBlock. Returns false (and does nothing) for any other pointer.
bool FreeLargeBlock(void* ptr);

// Bytes of application memory the kernel can still hand out.
std::size_t GetFreeAppMemory();
// Bytes that the heap has taken from it, but nobody uses. They're in many pieces. This looks at each
// of them, which can take some milliseconds.
std::size_t GetFreeHeapMemory();
// Whether the heap has a free piece of this size, or can still grow for it.
inline bool HasHeapSpace(std::size_t size)
{
  // (volatile: the compiler may leave out memory that nobody uses, and take it for granted.)
  void* volatile piece = std::malloc(size);
  const bool has_space = piece != nullptr;
  std::free(piece);
  return has_space;
}
// The same for several pieces at once. If much of the free memory is between others in the heap,
// there may be no single piece of that size.
inline bool HasHeapSpace(std::span<const std::size_t> sizes)
{
  std::vector<void*> pieces;
  pieces.reserve(sizes.size());
  bool has_space = true;
  for (const std::size_t size : sizes)
  {
    void* volatile new_piece = std::malloc(size);
    void* const piece = new_piece;
    has_space = piece != nullptr;
    if (!has_space)
      break;
    pieces.push_back(piece);
  }
  for (void* const piece : pieces)
    std::free(piece);
  return has_space;
}

// Total size of the blocks AllocateLargeBlock handed out that are still allocated.
std::size_t GetLargeBlockTotal();
}  // namespace Common::CTR
