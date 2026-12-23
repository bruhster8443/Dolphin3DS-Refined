// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>
#include <vector>

#include "Common/CommonTypes.h"

namespace Dolphin3DS::GameList
{
struct Entry
{
  std::string path;
  std::string title;     // internal name from the disc header, or the file name
  std::string game_id;   // e.g. GALE01
  std::string platform;  // "GC", "Wii", "DOL", ...
  std::string region;    // "USA", "Europe", "Japan", "Korea", or empty
  u64 size = 0;
};

// Lists games in `directory` using Dolphin's DiscIO to read disc headers.
std::vector<Entry> Scan(const std::string& directory);

struct Image
{
  std::vector<u8> rgba;
  int width = 0;
  int height = 0;
};

// The game's box art: Covers/<game ID>.png or Covers/<file name>.png, otherwise the banner that
// the disc carries. Returns false if there is neither.
bool LoadArt(const Entry& entry, Image* image);
}  // namespace Dolphin3DS::GameList
