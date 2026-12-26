// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <atomic>

#include "Common/CommonTypes.h"

namespace Fifo
{
// Where the game has copied (parts of) the EFB to, for textures. Most of these copies are made again
// in each frame, but others only once: icons, portraits, and previews of something. Nobody knows
// what happens to such a picture later, so the emulated RAM has to have it, and in time.
//
// Frames are counted by their XFB copies. Only the video thread adds copies. The CPU thread may look
// at the same time: what it gets can be a moment old.
class RecentCopies
{
public:
  void Clear()
  {
    for (Entry& entry : m_entries)
    {
      entry.frames.store(0, std::memory_order_relaxed);
      entry.in_a_row.store(0, std::memory_order_relaxed);
      entry.address.store(0, std::memory_order_relaxed);
      entry.last_frame.store(0, std::memory_order_relaxed);
    }
  }

  // Returns whether this is a copy that the game makes again and again.
  bool Add(u32 address, u32 frame)
  {
    Entry* oldest = &m_entries[0];
    for (Entry& entry : m_entries)
    {
      const u32 frames = entry.frames.load(std::memory_order_relaxed);
      const u32 age = frame - entry.last_frame.load(std::memory_order_relaxed);
      if (frames != 0 && entry.address.load(std::memory_order_relaxed) == address)
      {
        u32 new_frames = frames;
        if (age > MAX_AGE)
          new_frames = 1;
        else if (age != 0 && frames < USUAL_FRAMES)
          ++new_frames;
        entry.frames.store(new_frames, std::memory_order_relaxed);
        // In this order: see IsUsual().
        const u32 in_a_row = entry.in_a_row.load(std::memory_order_relaxed);
        if (age > MAX_GAP)
          entry.in_a_row.store(1, std::memory_order_relaxed);
        else if (age != 0)
          entry.in_a_row.store(in_a_row + 1, std::memory_order_relaxed);
        entry.last_frame.store(frame, std::memory_order_release);
        return new_frames >= USUAL_FRAMES;
      }
      if (oldest->frames.load(std::memory_order_relaxed) != 0 &&
          (frames == 0 || age > frame - oldest->last_frame.load(std::memory_order_relaxed)))
      {
        oldest = &entry;
      }
    }
    // The same here, so that the CPU thread never takes the new address for a usual one.
    oldest->in_a_row.store(1, std::memory_order_relaxed);
    oldest->address.store(address, std::memory_order_release);
    oldest->last_frame.store(frame, std::memory_order_release);
    oldest->frames.store(1, std::memory_order_relaxed);
    return false;
  }

  // Whether the game has made this copy in each of the last few frames, or nearly. Then, the video
  // thread has written to emulated RAM just recently, and FifoManager knows what to do about that.
  // The last one of these copies may not be done yet, so that one doesn't count.
  bool IsUsual(u32 address, u32 frame) const
  {
    for (const Entry& entry : m_entries)
    {
      if (entry.address.load(std::memory_order_acquire) != address)
        continue;
      const u32 last_frame = entry.last_frame.load(std::memory_order_acquire);
      if (entry.in_a_row.load(std::memory_order_acquire) > USUAL_FRAMES)
        return frame - last_frame <= MAX_GAP;
    }
    return false;
  }

private:
  // After so many frames, it's likely that more will follow.
  static constexpr u32 USUAL_FRAMES = 3;
  // After so many frames without it, it begins again.
  static constexpr u32 MAX_AGE = 30;
  // The game can have used the memory for something else in a longer gap than this.
  static constexpr u32 MAX_GAP = 4;

  struct Entry
  {
    std::atomic<u32> address{0};
    std::atomic<u32> last_frame{0};
    std::atomic<u32> frames{0};    // with this copy, up to USUAL_FRAMES; 0 = unused entry
    std::atomic<u32> in_a_row{0};  // of these frames, without a longer gap than MAX_GAP
  };
  std::array<Entry, 64> m_entries;
};
}  // namespace Fifo
