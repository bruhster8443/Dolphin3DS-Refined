// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Dolphin3DS/UI/Art.h"

#include <vector>

// DOLPHIN3DS_UI_ART is the path of resources/ui-art.bin: pictures one after the other, each with
// its width and height (16 bits each) and its pixels (ARGB).
__asm__(".section .rodata.dolphin3ds_ui_art, \"a\"\n"
        ".balign 4\n"
        ".global dolphin3ds_ui_art\n"
        "dolphin3ds_ui_art:\n"
        ".incbin \"" DOLPHIN3DS_UI_ART "\"\n"
        ".previous\n");
extern "C" const unsigned char dolphin3ds_ui_art[];

namespace Dolphin3DS::UI
{
Image LoadArt(Art art)
{
  const unsigned char* data = dolphin3ds_ui_art;
  for (int i = 0;; ++i)
  {
    const int width = data[0] | data[1] << 8;
    const int height = data[2] | data[3] << 8;
    data += 4;
    if (i == static_cast<int>(art))
    {
      Image image{width, height, std::vector<u32>(width * height)};
      for (u32& pixel : image.pixels)
      {
        pixel = data[0] | data[1] << 8 | data[2] << 16 | static_cast<u32>(data[3]) << 24;
        data += 4;
      }
      return image;
    }
    data += 4 * width * height;
  }
}

static void DrawCentered(Canvas& canvas, const Image& image, int center_x, int center_y)
{
  canvas.DrawImage({center_x - image.width / 2, center_y - image.height / 2, image.width,
                    image.height},
                   0, image);
}

void DrawArt(Canvas& canvas, Art art, int center_x, int center_y)
{
  DrawCentered(canvas, LoadArt(art), center_x, center_y);
}

void DrawArtSideways(Canvas& canvas, Art art, int center_x, int center_y)
{
  const Image image = LoadArt(art);
  Image turned{image.height, image.width, std::vector<u32>(image.pixels.size())};
  for (int y = 0; y < turned.height; ++y)
  {
    for (int x = 0; x < turned.width; ++x)
      turned.pixels[y * turned.width + x] = image.pixels[x * image.width + image.width - 1 - y];
  }
  DrawCentered(canvas, turned, center_x, center_y);
}
}  // namespace Dolphin3DS::UI
