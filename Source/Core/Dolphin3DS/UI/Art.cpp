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

void DrawArt(Canvas& canvas, Art art, int center_x, int center_y)
{
  const Image image = LoadArt(art);
  canvas.DrawImage({center_x - image.width / 2, center_y - image.height / 2, image.width,
                    image.height},
                   0, image);
}
}  // namespace Dolphin3DS::UI
