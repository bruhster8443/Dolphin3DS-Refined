// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Dolphin3DS/GameList.h"

#include <algorithm>
#include <map>
#include <memory>
#include <sstream>
#include <string_view>

#include "Common/Buffer.h"
#include "Common/FileSearch.h"
#include "Common/FileUtil.h"
#include "Common/Image.h"
#include "Common/IOFile.h"
#include "Common/StringUtil.h"
#include "DiscIO/Enums.h"
#include "DiscIO/Volume.h"
#include "Dolphin3DS/Settings.h"

namespace Dolphin3DS::GameList
{
namespace
{
// Opening a disc image to read its name costs several SD card reads (and, for Wii discs, an AES
// decryption), so names are kept in Cache/GameList.txt, keyed by path and file size.
// One line per game: size, platform, region, game ID, title, path, separated by tabs.
std::string CachePath()
{
  return File::GetUserPath(D_CACHE_IDX) + "GameList.txt";
}

std::string Sanitize(std::string text)
{
  std::replace(text.begin(), text.end(), '\t', ' ');
  std::replace(text.begin(), text.end(), '\n', ' ');
  std::replace(text.begin(), text.end(), '\r', ' ');
  return text;
}

std::map<std::string, Entry> LoadCache()
{
  std::map<std::string, Entry> cache;
  std::string contents;
  if (!File::ReadFileToString(CachePath(), contents))
    return cache;

  std::istringstream lines(contents);
  std::string line;
  while (std::getline(lines, line))
  {
    const std::vector<std::string> fields = SplitString(line, '\t');
    if (fields.size() != 6)
      continue;
    Entry entry;
    if (!TryParse(fields[0], &entry.size))
      continue;
    entry.platform = fields[1];
    entry.region = fields[2];
    entry.game_id = fields[3];
    entry.title = fields[4];
    entry.path = fields[5];
    cache.emplace(entry.path, std::move(entry));
  }
  return cache;
}

void SaveCache(const std::vector<Entry>& entries)
{
  std::string contents;
  for (const Entry& entry : entries)
  {
    contents += std::to_string(entry.size) + '\t' + Sanitize(entry.platform) + '\t' +
                Sanitize(entry.region) + '\t' +
                Sanitize(entry.game_id) + '\t' + Sanitize(entry.title) + '\t' +
                Sanitize(entry.path) + '\n';
  }
  File::CreateFullPath(CachePath());
  File::WriteStringToFile(CachePath(), contents);
}
const char* RegionName(DiscIO::Region region)
{
  switch (region)
  {
  case DiscIO::Region::NTSC_J:
    return "Japan";
  case DiscIO::Region::NTSC_U:
    return "USA";
  case DiscIO::Region::PAL:
    return "Europe";
  case DiscIO::Region::NTSC_K:
    return "Korea";
  default:
    return "";
  }
}

bool LoadCover(const std::string& path, Image* image)
{
  // Decoding takes four bytes a pixel, so an oversized picture is left alone.
  constexpr u64 MAX_FILE_SIZE = 4 * 1024 * 1024;
  constexpr u32 MAX_SIDE = 1024;

  File::IOFile file(path, "rb");
  if (!file)
    return false;
  const u64 size = file.GetSize();
  if (size < 24 || size > MAX_FILE_SIZE)
    return false;
  std::vector<u8> png(size);
  if (!file.ReadBytes(png.data(), png.size()))
    return false;

  // The width and height in the header, before anything is decoded.
  const auto big_endian = [&png](size_t at) {
    return u32(png[at]) << 24 | u32(png[at + 1]) << 16 | u32(png[at + 2]) << 8 | u32(png[at + 3]);
  };
  if (big_endian(16) > MAX_SIDE || big_endian(20) > MAX_SIDE)
    return false;

  Common::UniqueBuffer<u8> data;
  u32 width = 0;
  u32 height = 0;
  if (!Common::LoadPNG(png, &data, &width, &height))
    return false;
  image->rgba.assign(data.data(), data.data() + data.size());
  image->width = static_cast<int>(width);
  image->height = static_cast<int>(height);
  return true;
}

bool LoadBanner(const std::string& path, Image* image)
{
  const std::unique_ptr<DiscIO::Volume> volume = DiscIO::CreateVolume(path);
  if (!volume)
    return false;
  u32 width = 0;
  u32 height = 0;
  const std::vector<u32> banner = volume->GetBanner(&width, &height);
  if (width == 0 || height == 0 || banner.size() < size_t(width) * height)
    return false;
  // 0xAARRGGBB
  image->rgba.resize(size_t(width) * height * 4);
  for (size_t i = 0; i < size_t(width) * height; ++i)
  {
    image->rgba[i * 4 + 0] = u8(banner[i] >> 16);
    image->rgba[i * 4 + 1] = u8(banner[i] >> 8);
    image->rgba[i * 4 + 2] = u8(banner[i]);
    image->rgba[i * 4 + 3] = 0xff;
  }
  image->width = static_cast<int>(width);
  image->height = static_cast<int>(height);
  return true;
}
}  // namespace

bool LoadArt(const Entry& entry, Image* image)
{
  const std::string covers = Settings::CoversDir();
  if (!entry.game_id.empty() && LoadCover(covers + entry.game_id + ".png", image))
    return true;
  std::string name;
  SplitPath(entry.path, nullptr, &name, nullptr);
  if (LoadCover(covers + name + ".png", image))
    return true;
  return (entry.platform == "GC" || entry.platform == "Wii") && LoadBanner(entry.path, image);
}

std::vector<Entry> Scan(const std::string& directory)
{
  const std::map<std::string, Entry> cache = LoadCache();
  bool cache_changed = false;

  static constexpr std::string_view extensions[] = {".iso", ".gcm", ".ciso", ".gcz", ".rvz",
                                                    ".wia", ".tgc", ".dol",  ".elf", ".wbfs"};
  std::vector<Entry> entries;
  for (const std::string& path : Common::DoFileSearch(directory, extensions, true))
  {
    const u64 size = File::GetSize(path);
    if (const auto cached = cache.find(path);
        cached != cache.end() && cached->second.size == size && cached->second.platform != "?")
    {
      entries.push_back(cached->second);
      continue;
    }
    cache_changed = true;

    Entry entry;
    entry.path = path;
    entry.size = size;

    std::string name, extension;
    SplitPath(path, nullptr, &name, &extension);
    Common::ToLower(&extension);
    entry.title = name;

    if (extension == ".dol" || extension == ".elf")
    {
      entry.platform = "DOL";
    }
    else if (std::unique_ptr<DiscIO::Volume> volume = DiscIO::CreateVolume(path))
    {
      entry.game_id = volume->GetGameID();
      const std::string internal_name = volume->GetInternalName();
      if (!internal_name.empty())
        entry.title = internal_name;
      entry.platform = volume->GetVolumeType() == DiscIO::Platform::GameCubeDisc ? "GC" : "Wii";
      entry.region = RegionName(volume->GetRegion());
    }
    else
    {
      entry.platform = "?";
    }
    entries.push_back(std::move(entry));
  }

  std::sort(entries.begin(), entries.end(),
            [](const Entry& a, const Entry& b) { return a.title < b.title; });
  if (cache_changed || entries.size() != cache.size())
    SaveCache(entries);
  return entries;
}
}  // namespace Dolphin3DS::GameList
