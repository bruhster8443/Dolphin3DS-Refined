// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// "jit physics LOG": JitArm11's own versions of functions from a game's physics
// (JitArm11_NativeRoutines.cpp) against those functions. They're part of a game, so they aren't here:
// LOG is a dolphin.log that shows their code. The setting has to be NATIVE_PHYSICS=1.
namespace
{
constexpr u32 PHYSICS_ROTATION = 0x8030489c;
constexpr u32 PHYSICS_PROGRAM = 0x80003000;
constexpr u32 PHYSICS_OBJECTS = 0x80a00000;
constexpr u32 PHYSICS_OBJECT_SIZE = 256;
constexpr u32 PHYSICS_R2 = 0x80900000;
constexpr u32 PHYSICS_SP = 0x81700000;

// A rotation that's a bit off, as after a step of the game, or anything else.
std::array<float, 9> RotationInput(std::mt19937& rng, u32 i)
{
  const auto random = [&rng](float range) {
    return (float(rng() % 2000001) / 1000000.0f - 1.0f) * range;
  };
  std::array<float, 9> m{1, 0, 0, 0, 1, 0, 0, 0, 1};
  if (i == 0)
    return m;
  const u32 kind = i % 8;
  for (int axis = 0; axis < 3 && kind != 1; ++axis)
  {
    const float angle = random(3.2f), s = std::sin(angle), c = std::cos(angle);
    const int a = (axis + 1) % 3, b = (axis + 2) % 3;
    for (int row = 0; row < 3; ++row)
    {
      const float x = m[row * 3 + a], y = m[row * 3 + b];
      m[row * 3 + a] = c * x - s * y;
      m[row * 3 + b] = s * x + c * y;
    }
  }
  static constexpr float ERRORS[] = {0, 1e-3f, 1e-6f, 1e-2f, 0.3f, 1e-7f, 1.5f, 1e-4f};
  for (float& value : m)
    value += random(ERRORS[kind]);
  if (i % 1000 == 7)
    m[rng() % 9] = std::numeric_limits<float>::quiet_NaN();
  if (i % 1000 == 8)
    m[0] = m[1] = m[2] = 0;
  return m;
}

constexpr u32 PHYSICS_IMPULSE = 0x803040cc;
constexpr u32 PHYSICS_PARAMETERS = 0x80c00000;
// (Not where the other program was: the emulated instruction cache still has that one.)
constexpr u32 PHYSICS_IMPULSE_PROGRAM = 0x80005000;
constexpr u32 PHYSICS_PARAMETER_SIZE = 64;

// A body, and an impulse at a point of it. The kinds lead the function along its different ways.
void WriteImpulse(std::mt19937& rng, u32 kind, u32 object, u32 parameters)
{
  const auto random = [&rng](float range) {
    return (float(rng() % 2000001) / 1000000.0f - 1.0f) * range;
  };
  const auto write = [](u32 address, float value) {
    WriteGuest32(address, std::bit_cast<u32>(value));
  };
  for (u32 k = 0; k < PHYSICS_OBJECT_SIZE; k += 4)
    WriteGuest32(object + k, 0xcdcd0000 + k);
  std::array<float, 3> position, arm, impulse;
  for (u32 k = 0; k < 3; ++k)
  {
    position[k] = random(10);
    arm[k] = random(3);
    impulse[k] = random(5);
  }
  const u32 axis = rng() % 3;
  switch (kind)
  {
  case 1:  // too short to count
    for (float& value : impulse)
      value = random(1e-5f);
    break;
  case 2:  // straight towards the middle
    for (u32 k = 0; k < 3; ++k)
    {
      position[k] = float(int(rng() % 9) - 4);
      arm[k] = k == axis ? float(1 + rng() % 5) : 0;
      impulse[k] = k == axis ? -float(1 + rng() % 5) : 0;
    }
    break;
  case 3:  // nearly towards the middle
    for (u32 k = 0; k < 3; ++k)
      impulse[k] = arm[k] * -1.5f + random(0.01f);
    break;
  case 4:  // far off it
    for (float& value : arm)
      value *= 30;
    break;
  case 5:  // at the middle
    arm = {0, 0, 0};
    break;
  }
  // The axes of a rotation, a bit off.
  const std::array<float, 9> axes = RotationInput(rng, (rng() % 500) * 8 + 3);
  for (u32 k = 0; k < 9; ++k)
    write(object + 92 + 4 * k, kind == 6 ? random(2) : axes[k]);
  for (u32 k = 0; k < 3; ++k)
  {
    write(object + 4 + 4 * k, position[k]);
    write(parameters + 4 * k, position[k] + arm[k]);
    write(parameters + 12 + 4 * k, impulse[k]);
    // What's lowest and highest so far.
    write(object + 64 + 4 * k, random(4));
    write(object + 76 + 4 * k, random(4));
  }
  for (u32 k = 0; k < 9; ++k)
  {
    write(object + 164 + 24 * (k / 3) + 4 * (k % 3), random(1));
    write(object + 164 + 24 * (k / 3) + 4 * (k % 3) + 12, random(1));
  }
  write(object + 240, random(1) + 1);
  write(object + 244, kind == 7 ? 0.05f : random(4) + 4.5f);
  WriteGuest32(parameters + 24, rng() % 4 != 0);  // changes the speed
  WriteGuest32(parameters + 28, rng() % 4 != 0);  // and how it turns
  // The body's own friction, another one, or none at all.
  const u32 friction = rng() % 8;
  write(parameters + 32, friction == 0 ? 0.0f : friction < 4 ? -1.0f : std::abs(random(2)));
}

int ImpulseTest()
{
  constexpr u32 COUNT = 1000;
  constexpr u32 KINDS = 8;
  const auto write = [](u32 address, float value) {
    WriteGuest32(address, std::bit_cast<u32>(value));
  };
  const u32 program[] = {
      0x3fe00000 | (PHYSICS_OBJECTS >> 16),     // lis r31, objects
      0x3f800000 | (PHYSICS_PARAMETERS >> 16),  // lis r28, parameters
      0x3ba00000 | COUNT,                       // li r29, COUNT
      0x7fe3fb78,                               // loop: mr r3, r31
      0x7f84e378,                               // mr r4, r28
      0x38bc000c,                               // addi r5, r28, 12
      0x80dc0018,                               // lwz r6, 24(r28)
      0x80fc001c,                               // lwz r7, 28(r28)
      0xc03c0020,                               // lfs f1, 32(r28)
      0x48000001 | ((PHYSICS_IMPULSE - (PHYSICS_IMPULSE_PROGRAM + 36)) & 0x03fffffc),  // bl
      0x3bff0000 | PHYSICS_OBJECT_SIZE,                                        // addi r31
      0x3b9c0000 | PHYSICS_PARAMETER_SIZE,                                     // addi r28
      0x37bdffff,                                                              // subic. r29
      0x4082ffd8,                                                              // bne loop
      0x48000000 | ((END_PC - (PHYSICS_IMPULSE_PROGRAM + 56)) & 0x03fffffc),           // b end
  };
  for (size_t i = 0; i < std::size(program); ++i)
    WriteGuest32(PHYSICS_IMPULSE_PROGRAM + i * 4, program[i]);

  int failures = 0;
  const u32 old_poll_period = g_poll_period;
  for (u32 kind = 0; kind < KINDS; ++kind)
  {
    g_poll_period = kind % 3 == 0 ? 10000 : kind % 3 == 1 ? 100000 : 700;
    // The game's constants, or ones like them.
    write(PHYSICS_R2 - 7216, 0.0f);
    write(PHYSICS_R2 - 7212, 1.0f);
    write(PHYSICS_R2 - 7208, -0.75f);
    write(PHYSICS_R2 - 7204, 1e-3f);
    write(PHYSICS_R2 - 7200, kind == 2 ? 0.0f : 1e-5f);
    std::vector<u32> results[2];
    u64 ticks[2];
    u32 natives = 0;
    for (int use_jit = 0; use_jit < 2; ++use_jit)
    {
      std::mt19937 rng(kind + 1);
      g_jit->ClearCache();
      g_ppc->gpr[1] = PHYSICS_SP;
      g_ppc->gpr[2] = PHYSICS_R2;
      g_ppc->gpr[13] = PHYSICS_R2;
      for (u32 i = 14; i < 32; ++i)
        g_ppc->ps[i].SetBoth(double(i) + 0.5, double(i) + 0.25);
      LR(*g_ppc) = END_PC;
      for (u32 i = 0; i < COUNT; ++i)
      {
        WriteImpulse(rng, kind, PHYSICS_OBJECTS + i * PHYSICS_OBJECT_SIZE,
                     PHYSICS_PARAMETERS + i * PHYSICS_PARAMETER_SIZE);
      }
      g_ppc->pc = g_ppc->npc = PHYSICS_IMPULSE_PROGRAM;
      g_max_ticks = g_system->GetCoreTiming().GetTicks() + 400'000'000;
      const u32 before = HarnessAccess::GetNativeImpulses(*g_jit);
      const u64 arm_cycles = g_sim.now;
      ticks[use_jit] = RunCore(use_jit != 0);
      if (use_jit)
      {
        natives = HarnessAccess::GetNativeImpulses(*g_jit) - before;
        printf("  (%llu ARM cycles for each, without what C++ takes)\n",
               (unsigned long long)((g_sim.now - arm_cycles) / COUNT));
      }
      failures += g_timeout;
      for (u32 a = 0; a < COUNT * PHYSICS_OBJECT_SIZE; a += 4)
        results[use_jit].push_back(ReadGuest32(PHYSICS_OBJECTS + a));
      results[use_jit].push_back(g_ppc->gpr[1]);
      for (u32 i = 13; i < 32; ++i)
        results[use_jit].push_back(g_ppc->gpr[i]);
      for (u32 i = 14; i < 32; ++i)
      {
        for (const u64 value : {g_ppc->ps[i].PS0AsU64(), g_ppc->ps[i].PS1AsU64()})
          results[use_jit].insert(results[use_jit].end(), {u32(value), u32(value >> 32)});
      }
    }
    u32 different = 0;
    for (u32 i = 0; i < results[0].size(); ++i)
    {
      const auto is_nan = [](u32 v) { return (v & 0x7fffffff) > 0x7f800000; };
      if (results[0][i] == results[1][i] || (is_nan(results[0][i]) && is_nan(results[1][i])))
        continue;
      if (++different <= (getenv("SHOW") ? 40 : 5))
        printf("  object %u word %u: %08x, not %08x\n", i / 64, i % 64, results[1][i], results[0][i]);
    }
    const double off = double(ticks[1]) / double(ticks[0]) - 1;
    const bool ok = different == 0 && natives == COUNT && std::abs(off) < 0.005;
    failures += !ok;
    printf("impulses, kind %u: %s, %u of %u by C++, %u words different, %llu ticks "
           "(interpreter %llu, %+.2f%%)\n",
           kind, ok ? "ok" : "WRONG", natives, COUNT, different, (unsigned long long)ticks[1],
           (unsigned long long)ticks[0], off * 100);
  }
  g_poll_period = old_poll_period;

  // Without one of the functions that it stands for, it must not run.
  WriteGuest32(0x803047a4 + 4, 0x60000000);
  g_ppc->iCache.Invalidate(g_system->GetMemory(), g_system->GetJitInterface(), 0x803047a4 + 4);
  g_ppc->gpr[1] = PHYSICS_SP;
  g_ppc->pc = g_ppc->npc = PHYSICS_IMPULSE_PROGRAM;
  g_max_ticks = g_system->GetCoreTiming().GetTicks() + 400'000'000;
  const u32 before = HarnessAccess::GetNativeImpulses(*g_jit);
  RunCore(true);
  const u32 after_change = HarnessAccess::GetNativeImpulses(*g_jit) - before;
  printf("after a change of the code: %u impulses by C++\n", after_change);
  return failures + (after_change != 0);
}
}  // namespace

static int PhysicsMain(const char* path)
{
  FILE* const file = fopen(path, "r");
  if (!file)
  {
    perror(path);
    return 2;
  }
  memset(g_ram, 0, RAM_SIZE);
  InitGuest(0x0000A032);
  ChooseMultiplyAdds();
  HarnessAccess::RebuildHostPageTable(*g_jit);
  u32 words = 0;
  std::vector<char> line(1 << 20);
  while (fgets(line.data(), line.size(), file))
  {
    u32 address;
    int used;
    if (line[0] != ' ' || sscanf(line.data(), " %8x:%n", &address, &used) != 1 ||
        address >= 0x00800000)
    {
      continue;
    }
    const char* p = line.data() + used;
    for (u32 word; sscanf(p, " %8x%n", &word, &used) == 1; p += used, address += 4, ++words)
      WriteGuest32(0x80000000 | address, word);
  }
  fclose(file);
  const auto write_float = [](u32 address, float value) {
    WriteGuest32(address, std::bit_cast<u32>(value));
  };
  write_float(PHYSICS_R2 - 7196, 2.9999f);
  write_float(PHYSICS_R2 - 7212, 1.0f);
  write_float(PHYSICS_R2 - 7192, 0.5f);
  write_float(PHYSICS_R2 - 28016, 0.5f);
  write_float(PHYSICS_R2 - 28012, 3.0f);
  // What sqrt() needs for its result.
  for (u32 i = 0; i < 146; ++i)
  {
    const u32 word = ReadGuest32(0x8009b290 + i * 4);
    if (word >> 16 == 0xc802)  // lfd f0, x(r2)
      WriteGuest32(PHYSICS_R2 + s16(word), 0x3ff00000);
  }
  printf("%u words of code\n", words);

  constexpr u32 COUNT = 4000;
  // for each object: rotation(object)
  const u32 program[] = {
      0x3fe00000 | (PHYSICS_OBJECTS >> 16),                           // lis r31, objects
      0x3ba00000 | COUNT,                                             // li r29, COUNT
      0x7fe3fb78,                                                     // loop: mr r3, r31
      0x48000001 | ((PHYSICS_ROTATION - (PHYSICS_PROGRAM + 12)) & 0x03fffffc),  // bl
      0x3bff0000 | PHYSICS_OBJECT_SIZE,                               // addi r31, r31, size
      0x37bdffff,                                                     // subic. r29, r29, 1
      0x4082fff0,                                                     // bne loop
      0x48000000 | ((END_PC - (PHYSICS_PROGRAM + 28)) & 0x03fffffc),  // b end
  };
  for (size_t i = 0; i < std::size(program); ++i)
    WriteGuest32(PHYSICS_PROGRAM + i * 4, program[i]);

  int failures = 0;
  const u32 old_poll_period = g_poll_period;
  for (const u32 period : {10000u, 100000u, 700u})
  {
    g_poll_period = period;
    std::vector<u32> results[2];
    u64 ticks[2];
    u32 natives = 0;
    for (int use_jit = 0; use_jit < 2; ++use_jit)
    {
      std::mt19937 rng(period);
      g_jit->ClearCache();
      for (u32 i = 0; i < 32; ++i)
      {
        g_ppc->gpr[i] = 0x01000000 + i;
        g_ppc->ps[i].SetPS0(double(i) + 0.5);
        g_ppc->ps[i].SetPS1(double(i) + 0.25);
      }
      g_ppc->gpr[1] = PHYSICS_SP;
      g_ppc->gpr[2] = PHYSICS_R2;
      g_ppc->gpr[13] = PHYSICS_R2;  // sqrt() of what isn't a number sets errno
      LR(*g_ppc) = END_PC;
      for (u32 i = 0; i < COUNT; ++i)
      {
        const u32 object = PHYSICS_OBJECTS + i * PHYSICS_OBJECT_SIZE;
        for (u32 k = 0; k < PHYSICS_OBJECT_SIZE; k += 4)
          WriteGuest32(object + k, 0xcdcd0000 + k);
        const std::array<float, 9> m = RotationInput(rng, i);
        for (u32 k = 0; k < 9; ++k)
          write_float(object + 92 + k * 4, m[k]);
      }
      g_ppc->pc = g_ppc->npc = PHYSICS_PROGRAM;
      g_max_ticks = g_system->GetCoreTiming().GetTicks() + 400'000'000;
      const u32 before = HarnessAccess::GetNativeRotations(*g_jit);
      const u64 arm_cycles = g_sim.now;
      ticks[use_jit] = RunCore(use_jit != 0);
      if (use_jit)
        printf("  (%llu ARM cycles for each, without what C++ takes)\n",
               (unsigned long long)((g_sim.now - arm_cycles) / COUNT));
      if (use_jit)
        natives = HarnessAccess::GetNativeRotations(*g_jit) - before;
      failures += g_timeout;
      for (u32 a = 0; a < COUNT * PHYSICS_OBJECT_SIZE; a += 4)
        results[use_jit].push_back(ReadGuest32(PHYSICS_OBJECTS + a));
      // What functions have to leave as it is.
      results[use_jit].push_back(g_ppc->gpr[1]);
      for (u32 i = 13; i < 32; ++i)
        results[use_jit].push_back(g_ppc->gpr[i]);
      for (u32 i = 14; i < 32; ++i)
      {
        for (const u64 value : {g_ppc->ps[i].PS0AsU64(), g_ppc->ps[i].PS1AsU64()})
          results[use_jit].insert(results[use_jit].end(), {u32(value), u32(value >> 32)});
      }
    }
    u32 different = 0;
    for (u32 i = 0; i < results[0].size(); ++i)
    {
      // (The sign and the bits of a NaN are the JIT's own matter.)
      const auto is_nan = [](u32 v) { return (v & 0x7fffffff) > 0x7f800000; };
      if (results[0][i] == results[1][i] || (is_nan(results[0][i]) && is_nan(results[1][i])))
        continue;
      if (++different <= (getenv("SHOW") ? 40 : 5))
        printf("  object %u word %u: %08x, not %08x\n", i / 64, i % 64, results[1][i], results[0][i]);
    }
    const double off = double(ticks[1]) / double(ticks[0]) - 1;
    const bool ok = different == 0 && natives > COUNT * 9 / 10 && std::abs(off) < 0.02;
    failures += !ok;
    printf("rotations, slices of %u: %s, %u of %u by C++, %u words different, %llu ticks "
           "(interpreter %llu, %+.2f%%)\n",
           period, ok ? "ok" : "WRONG", natives, COUNT, different, (unsigned long long)ticks[1],
           (unsigned long long)ticks[0], off * 100);
  }
  g_poll_period = old_poll_period;

  // Without the code that it stands for, it must not run.
  WriteGuest32(PHYSICS_ROTATION + 40 * 4, 0x60000000);
  // (As icbi does.)
  g_ppc->iCache.Invalidate(g_system->GetMemory(), g_system->GetJitInterface(),
                           PHYSICS_ROTATION + 40 * 4);
  g_ppc->gpr[1] = PHYSICS_SP;
  g_ppc->pc = g_ppc->npc = PHYSICS_PROGRAM;
  g_max_ticks = g_system->GetCoreTiming().GetTicks() + 400'000'000;
  const u32 before = HarnessAccess::GetNativeRotations(*g_jit);
  RunCore(true);
  const u32 after_change = HarnessAccess::GetNativeRotations(*g_jit) - before;
  printf("after a change of the code: %u by C++\n", after_change);
  failures += after_change != 0;
  failures += ImpulseTest();
  return failures != 0;
}
