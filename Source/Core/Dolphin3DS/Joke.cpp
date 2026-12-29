// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Dolphin3DS/Joke.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "Common/Logging/Log.h"
#include "Dolphin3DS/Display.h"
#include "Dolphin3DS/Present.h"
#include "Dolphin3DS/UI/Canvas.h"
#include "Dolphin3DS/UI/Screens.h"

namespace Dolphin3DS
{
namespace
{
constexpr const char* PICTURE_FILE = "romfs:/Joke/him.rgba";
constexpr const char* SOUND_FILE = "romfs:/Joke/countdown.pcm";  // 16 bit, mono

// The picture's size, and the size that it's drawn with.
constexpr int PICTURE_WIDTH = 73;
constexpr int PICTURE_HEIGHT = 125;
constexpr size_t PICTURE_SIZE = PICTURE_WIDTH * PICTURE_HEIGHT * 4;
constexpr int WIDTH = 129;
constexpr int HEIGHT = 220;

constexpr int SCREEN_WIDTH = UI::TOP_WIDTH;
constexpr int SCREEN_HEIGHT = UI::SCREEN_HEIGHT;
// He stands on the bottom edge.
constexpr int Y = SCREEN_HEIGHT - HEIGHT;
// Where he is when all of him has just come in.
constexpr int ALL_IN_X = SCREEN_WIDTH - WIDTH;
constexpr int PEEK_X = SCREEN_WIDTH - WIDTH / 2;

constexpr u64 MIN_FIRST_WAIT_MS = 15'000;
constexpr u64 MAX_FIRST_WAIT_MS = 30'000;
constexpr u64 MIN_WAIT_MS = 60'000;
constexpr u64 MAX_WAIT_MS = 180'000;
// After a visit that couldn't happen.
constexpr u64 RETRY_WAIT_MS = 10'000;
constexpr u64 MAX_PREPARE_MS = 2000;

constexpr u64 NORMAL_MS = 1500;
constexpr u64 SLOW_MS = 8000;
constexpr u64 PEEK_MOVE_MS = 600;
constexpr u64 PEEK_STARE_MS = 2000;

// The top screen turns white gently, not at once.
constexpr u64 FADE_MS = 800;
constexpr u64 REDRAW_MS = 250;
constexpr u64 EXIT_HOLD_MS = 800;

// Beside the game's sound, which has channel 0.
constexpr int CHANNEL = 1;
constexpr float SOUND_RATE = 22050.0f;
constexpr u32 SOUND_SAMPLES = 4096;  // in each of the two buffers

// The top screen's pixels are one column after the other, each from the bottom up.
constexpr size_t PixelIndex(int x, int y)
{
  return size_t(x) * SCREEN_HEIGHT + (SCREEN_HEIGHT - 1 - y);
}
}  // namespace

Joke::Joke() : m_random(static_cast<u32>(svcGetSystemTick()))
{
  m_wait_left =
      MIN_FIRST_WAIT_MS + m_random() % (MAX_FIRST_WAIT_MS - MIN_FIRST_WAIT_MS + 1);
  std::FILE* const file = std::fopen(PICTURE_FILE, "rb");
  if (!file)
  {
    WARN_LOG_FMT(COMMON, "Joke: no picture");
    return;
  }
  // malloc() and not new: if there's no memory, there's just no joke.
  m_picture = static_cast<u8*>(std::malloc(PICTURE_SIZE));
  if (m_picture && std::fread(m_picture, 1, PICTURE_SIZE, file) != PICTURE_SIZE)
  {
    std::free(m_picture);
    m_picture = nullptr;
  }
  std::fclose(file);
  m_last_update = osGetTime();
}

Joke::~Joke()
{
  StopSound();
  if (m_state != State::Waiting)
    Present::GiveScreenBack();
  std::free(m_picture);
}

bool Joke::Update(bool game_loaded, bool game_runs)
{
  if (!m_picture || m_state == State::Prank)
    return false;

  const u64 now = osGetTime();
  // By the clock, so that he's as fast in a slow game. A long gap is the HOME Menu or sleep mode.
  const u64 since_last = std::min<u64>(now - m_last_update, 250);
  m_last_update = now;
  // The time until a visit goes on in the game's menu. A visit itself waits there.
  const u64 passed = game_runs ? since_last : 0;

  switch (m_state)
  {
  case State::Waiting:
    if (game_loaded)
      m_wait_left -= std::min(since_last, m_wait_left);
    if (m_wait_left > 0 || !game_runs)
      break;
    {
      const u32 roll = m_random() % 20;
      // Until the prank screen has been there, he always comes all the way.
      const bool peeks = m_has_pranked && (m_random() & 0x100) != 0;
      m_visit = roll == 0 ? Visit::Slow : peeks ? Visit::Peek : Visit::Normal;
    }
    m_state = State::Preparing;
    m_time = 0;
    Present::TakeScreen();
    break;

  case State::Preparing:
    m_time += passed;
    if (Present::HasPicture())
    {
      m_state = State::Visiting;
      m_time = 0;
    }
    else if (m_time > MAX_PREPARE_MS)
    {
      Leave(RETRY_WAIT_MS);
    }
    break;

  case State::Visiting:
  {
    m_time += passed;
    int x = 0;
    if (!GetPosition(m_time, &x))
    {
      Leave(MIN_WAIT_MS + m_random() % (MAX_WAIT_MS - MIN_WAIT_MS + 1));
      break;
    }
    if (game_runs && !m_has_pranked && m_visit != Visit::Peek && x <= ALL_IN_X)
    {
      StartPrank(now);
      return true;
    }
    Present::ShowPicture([this, x](u32* pixels) { DrawHim(pixels, x); });
    break;
  }

  case State::Prank:
    break;
  }
  return false;
}

bool Joke::GetPosition(u64 time, int* x) const
{
  const auto between = [](int from, int to, u64 part, u64 whole) {
    return from + static_cast<int>((to - from) * static_cast<s64>(part) / static_cast<s64>(whole));
  };
  if (m_visit != Visit::Peek)
  {
    const u64 duration = m_visit == Visit::Slow ? SLOW_MS : NORMAL_MS;
    *x = between(SCREEN_WIDTH, -WIDTH, time, duration);
    return time < duration;
  }
  if (time < PEEK_MOVE_MS)
    *x = between(SCREEN_WIDTH, PEEK_X, time, PEEK_MOVE_MS);
  else if (time < PEEK_MOVE_MS + PEEK_STARE_MS)
    *x = PEEK_X;
  else
    *x = between(PEEK_X, SCREEN_WIDTH, time - PEEK_MOVE_MS - PEEK_STARE_MS, PEEK_MOVE_MS);
  return time < 2 * PEEK_MOVE_MS + PEEK_STARE_MS;
}

void Joke::DrawHim(u32* pixels, int x) const
{
  const int first = std::max(-x, 0);
  const int end = std::min(WIDTH, SCREEN_WIDTH - x);
  for (int dx = first; dx < end; ++dx)
  {
    for (int dy = 0; dy < HEIGHT; ++dy)
    {
      const u8* const p = m_picture + (size_t(dy * PICTURE_HEIGHT / HEIGHT) * PICTURE_WIDTH +
                                       dx * PICTURE_WIDTH / WIDTH) *
                                          4;
      const u32 alpha = p[3];
      if (alpha == 0)
        continue;
      u32& pixel = pixels[PixelIndex(x + dx, Y + dy)];
      const auto mix = [alpha](u32 over, u32 under) {
        return (over * alpha + under * (255 - alpha)) / 255;
      };
      pixel = mix(p[0], pixel >> 24) << 24 | mix(p[1], pixel >> 16 & 0xFF) << 16 |
              mix(p[2], pixel >> 8 & 0xFF) << 8 | 0xFF;
    }
  }
}

void Joke::Leave(u64 next_visit_ms)
{
  // A last picture without him, in case the game's next one takes a while.
  if (Present::HasPicture())
    Present::ShowPicture([](u32*) {});
  Present::GiveScreenBack();
  m_state = State::Waiting;
  m_wait_left = next_visit_ms;
}

void Joke::StartPrank(u64 now)
{
  m_state = State::Prank;
  m_has_pranked = true;
  m_prank_start = now;
  m_next_prank_draw = 0;
  m_select_since = 0;
  m_sound_started = false;
}

bool Joke::UpdatePrank()
{
  const u64 now = osGetTime();
  if ((hidKeysDown() & KEY_SELECT) != 0)
    m_select_since = now;
  if ((hidKeysHeld() & KEY_SELECT) == 0)
    m_select_since = 0;
  if (m_select_since != 0 && now - m_select_since >= EXIT_HOLD_MS)
  {
    StopSound();
    Leave(MIN_WAIT_MS + m_random() % (MAX_WAIT_MS - MIN_WAIT_MS + 1));
    m_last_update = now;
    return true;
  }

  // That it's a prank is there from the first moment on.
  const u64 time = now - m_prank_start;
  if (now >= m_next_prank_draw)
  {
    DrawPrankBottom();
    DrawPrankTop(time);
    if (time >= FADE_MS)
      m_next_prank_draw = now + REDRAW_MS;
  }
  if (time >= FADE_MS && !std::exchange(m_sound_started, true))
    StartSound();
  FeedSound();
  return false;
}

void Joke::DrawPrankTop(u64 time) const
{
  if (time < FADE_MS)
  {
    const u32 white = static_cast<u32>(time * 256 / FADE_MS);
    Present::ShowPicture([this, white](u32* pixels) {
      for (size_t i = 0; i < size_t(SCREEN_WIDTH) * SCREEN_HEIGHT; ++i)
      {
        const u32 pixel = pixels[i];
        const auto lighten = [white](u32 value) { return value + (255 - value) * white / 256; };
        pixels[i] = lighten(pixel >> 24) << 24 | lighten(pixel >> 16 & 0xFF) << 16 |
                    lighten(pixel >> 8 & 0xFF) << 8 | 0xFF;
      }
      DrawHim(pixels, ALL_IN_X);
    });
    return;
  }

  Present::ShowPicture([this](u32* pixels) {
    // The canvas draws 2 bytes per pixel into the first half of the screen's memory, which is then
    // widened from the end to the start. That needs no memory of its own.
    u8* const bytes = reinterpret_cast<u8*>(pixels);
    UI::Canvas canvas(reinterpret_cast<u16*>(bytes), SCREEN_WIDTH, SCREEN_HEIGHT);
    canvas.FillRect({0, 0, SCREEN_WIDTH, SCREEN_HEIGHT}, {255, 255, 255});
    constexpr UI::Color INK{0, 0, 0};
    canvas.DrawParagraph({16, 40, ALL_IN_X - 32, 30}, "Wii Wii Wii Wii", UI::Font::Title, INK);
    canvas.DrawParagraph({16, 90, ALL_IN_X - 32, 130},
                         "Your 3DS has been hacked, locked, encrypted, and will not come back "
                         "unless you email ____._____@____.com",
                         UI::Font::Strong, INK);
    for (size_t i = size_t(SCREEN_WIDTH) * SCREEN_HEIGHT; i-- > 0;)
    {
      u16 color;
      std::memcpy(&color, bytes + i * 2, sizeof(color));
      const u32 red = color >> 11;
      const u32 green = color >> 5 & 0x3F;
      const u32 blue = color & 0x1F;
      pixels[i] = (red << 3 | red >> 2) << 24 | (green << 2 | green >> 4) << 16 |
                  (blue << 3 | blue >> 2) << 8 | 0xFF;
    }
    DrawHim(pixels, ALL_IN_X);
  });
}

void Joke::DrawPrankBottom() const
{
  Display::Picture picture(Display::Screen::Bottom);
  UI::Canvas& canvas = picture.GetCanvas();
  canvas.FillRect({0, 0, UI::BOTTOM_WIDTH, SCREEN_HEIGHT}, {0, 0, 0});
  canvas.DrawParagraph({20, 50, UI::BOTTOM_WIDTH - 40, SCREEN_HEIGHT - 60},
                       "This is a prank, if you wish to exit this screen, hold down SELECT.\n\n"
                       "If you want to experiment with real Wii emulation, please check out the "
                       "PoC emulator under the name of 'Dolphin3DS'",
                       UI::Font::Strong, {255, 255, 255}, UI::Align::Center);
}

void Joke::StartSound()
{
  // (The game's sound has started the DSP already, unless it's switched off. It counts its users.)
  if (R_FAILED(ndspInit()))
    return;
  m_has_dsp = true;
  m_sound_file = std::fopen(SOUND_FILE, "rb");
  m_sound_memory = static_cast<s16*>(linearAlloc(2 * SOUND_SAMPLES * sizeof(s16)));
  if (!m_sound_file || !m_sound_memory)
    return;

  ndspChnReset(CHANNEL);
  ndspChnSetInterp(CHANNEL, NDSP_INTERP_LINEAR);
  ndspChnSetRate(CHANNEL, SOUND_RATE);
  ndspChnSetFormat(CHANNEL, NDSP_FORMAT_MONO_PCM16);
  float mix[12] = {};
  mix[0] = mix[1] = 1.0f;
  ndspChnSetMix(CHANNEL, mix);
  for (int i = 0; i < 2; ++i)
  {
    m_waves[i] = {};
    m_waves[i].data_vaddr = m_sound_memory + i * SOUND_SAMPLES;
    m_waves[i].status = NDSP_WBUF_DONE;
  }
}

// The sound plays once, a bit at a time from the file, so that it needs hardly any memory.
void Joke::FeedSound()
{
  if (!m_sound_file || !m_sound_memory)
    return;
  for (ndspWaveBuf& wave : m_waves)
  {
    if (wave.status != NDSP_WBUF_DONE && wave.status != NDSP_WBUF_FREE)
      continue;
    s16* const samples = wave.data_pcm16;
    const size_t count = std::fread(samples, sizeof(s16), SOUND_SAMPLES, m_sound_file);
    if (count == 0)
      return;
    wave.nsamples = static_cast<u32>(count);
    DSP_FlushDataCache(samples, count * sizeof(s16));
    ndspChnWaveBufAdd(CHANNEL, &wave);
  }
}

void Joke::StopSound()
{
  if (!m_has_dsp)
    return;
  ndspChnWaveBufClear(CHANNEL);
  ndspExit();
  m_has_dsp = false;
  if (m_sound_memory)
    linearFree(m_sound_memory);
  m_sound_memory = nullptr;
  if (m_sound_file)
    std::fclose(m_sound_file);
  m_sound_file = nullptr;
}
}  // namespace Dolphin3DS
