// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// PC test: only what the renderer uses.
#pragma once
#include "Common/CommonTypes.h"
#include "VideoCommon/LateReadCheck.h"
namespace Fifo
{
struct FifoManager
{
  void OnRamWrite() { ++s_num_ram_writes; }
  void OnOwnWrite(const u8*, u32) {}
  void OnRamRead(const u8*, u32, LateReadCheck::Kind) {}
  bool IsGameAhead() const { return s_is_game_ahead; }
  bool IsOneTimeCopy() const { return s_is_one_time_copy; }

  static inline bool s_is_game_ahead = false;
  static inline bool s_is_one_time_copy = false;
  static inline u32 s_num_ram_writes = 0;
};
}  // namespace Fifo
