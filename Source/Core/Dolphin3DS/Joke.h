// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>
#include <cstdio>
#include <random>

#include "Common/CTR/CTRInclude.h"
#include "Common/CommonTypes.h"

// The joke of this edition: while a game runs, someone slides across the top screen. The first time
// he's all the way in, he "takes the 3DS over", until SELECT is held. It's all a picture and a sound
// of the app: nothing of the emulated console or of the SD card is touched.
namespace Dolphin3DS
{
class Joke
{
public:
  // Loads the picture. Without it, there's no joke.
  Joke();
  ~Joke();
  Joke(const Joke&) = delete;
  Joke(Joke&&) = delete;
  Joke& operator=(const Joke&) = delete;
  Joke& operator=(Joke&&) = delete;

  // Once per turn of the game's loop. `game_loaded`: the game has got going, also if its menu is
  // open now; that time counts until the next visit. `game_runs`: it isn't paused or behind a menu;
  // only then he's on the move. Returns true when the prank screen starts: the game has to be paused
  // then.
  bool Update(bool game_loaded, bool game_runs);

  bool IsPranking() const { return m_state == State::Prank; }
  // Instead of Update() while IsPranking(), after hidScanInput(). Returns true once SELECT has been
  // held: the game goes on then.
  bool UpdatePrank();

private:
  enum class State
  {
    Waiting,
    Preparing,  // for the game's picture, to draw him over
    Visiting,
    Prank,
  };
  enum class Visit
  {
    Normal,
    Peek,
    Slow,
  };

  // His left edge on the top screen; false when the visit is over.
  bool GetPosition(u64 time, int* x) const;
  void DrawHim(u32* pixels, int x) const;
  void Leave(u64 next_visit_ms);
  void StartPrank(u64 now);
  void DrawPrankTop(u64 time) const;
  void DrawPrankBottom() const;
  void StartSound();
  void FeedSound();
  void StopSound();

  u8* m_picture = nullptr;  // RGBA, row by row
  State m_state = State::Waiting;
  Visit m_visit = Visit::Normal;
  std::minstd_rand m_random;
  u64 m_last_update = 0;
  u64 m_wait_left = 0;  // ms
  u64 m_time = 0;       // ms in the current state
  bool m_has_pranked = false;

  u64 m_prank_start = 0;
  u64 m_next_prank_draw = 0;
  u64 m_select_since = 0;

  std::FILE* m_sound_file = nullptr;
  s16* m_sound_memory = nullptr;
  ndspWaveBuf m_waves[2]{};
  bool m_has_dsp = false;
  bool m_sound_started = false;
};
}  // namespace Dolphin3DS
