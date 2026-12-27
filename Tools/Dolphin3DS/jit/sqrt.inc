// "jit sqrt CODE": JitArm11's own square root (JitArm11_NativeRoutines.cpp) against the function
// that it stands for. CODE has that function's 146 instructions as hex words, one per line, as a log
// shows them: it's part of a game, so it isn't here. The settings have to be NATIVE_SQRT=1 and ABI=0,
// as the programs look at registers that functions don't return anything in.
namespace
{
constexpr u32 SQRT_PROGRAM = 0x80008000;
constexpr u32 SQRT_FUNCTION = 0x80009000;
constexpr u32 SQRT_WRAPPER = 0x80009800;  // "b sqrt", which is what programs call
constexpr u32 SQRT_R2 = 0x80108000;
constexpr u32 SQRT_R13 = 0x80118000;
constexpr s32 SQRT_ONE_OFFSET = -28576;

struct SqrtState
{
  std::array<u32, 32> gpr;
  std::array<u64, 2> ps;
  u32 cr, ca, fpscr;
  std::array<u32, 12> stack;
  u32 cycles;
};

u64 SqrtInput(std::mt19937_64& rng, u32 i)
{
  static constexpr u64 SPECIAL[] = {0,
                                    0x8000000000000000,
                                    0x3ff0000000000000,
                                    0x4000000000000000,
                                    0x4010000000000000,
                                    0x3fe0000000000000,
                                    0x0010000000000000,
                                    0x000fffffffffffff,
                                    0x0000000000000001,
                                    0x7fefffffffffffff,
                                    0x7ff0000000000000,
                                    0xfff0000000000000,
                                    0x7ff8000000000000,
                                    0xbff0000000000000,
                                    0x3fefffffffffffff,
                                    0x3ff0000000000001,
                                    0x3ffffffffffffffe,
                                    0x43f0000000000000,
                                    0x7fdfffffffffffff};
  if (i < std::size(SPECIAL))
    return SPECIAL[i];
  const u64 r = rng();
  switch (r % 4)
  {
  case 0:
    return rng();
  case 1:  // squares of small numbers, which come out exactly
    return std::bit_cast<u64>(double(rng() % 100000) * double(rng() % 7 + 1) *
                              double(rng() % 7 + 1));
  case 2:  // as floats, which is what games mostly have
    return std::bit_cast<u64>(double(float(rng() % 1000000) / 997.0f));
  default:
    return rng() & 0x7fffffffffffffff;
  }
}
}  // namespace

static int SqrtMain(const char* path)
{
  std::vector<u32> words;
  FILE* const file = fopen(path, "r");
  if (!file)
  {
    perror(path);
    return 2;
  }
  for (u32 word; fscanf(file, "%x", &word) == 1;)
    words.push_back(word);
  fclose(file);

  memset(g_ram, 0, RAM_SIZE);
  InitGuest(0x0000A032);
  HarnessAccess::RebuildHostPageTable(*g_jit);
  for (size_t i = 0; i < words.size(); ++i)
    WriteGuest32(SQRT_FUNCTION + i * 4, words[i]);
  WriteGuest32(SQRT_R2 + SQRT_ONE_OFFSET, 0x3ff00000);
  // The function doesn't write to anything but its stack frame.
  const auto set_up = [&](u64 x, std::mt19937_64 rng) {
    for (u32 i = 0; i < 32; ++i)
      g_ppc->gpr[i] = u32(rng());
    g_ppc->gpr[1] = 0x81700000;
    g_ppc->gpr[2] = SQRT_R2;
    g_ppc->gpr[13] = SQRT_R13;
    for (u32 i = 0; i < 12; ++i)
      WriteGuest32(0x81700000 - 40 + i * 4, u32(rng()));
    g_ppc->ps[0].SetPS0(rng());
    g_ppc->ps[1].SetPS0(x);
    g_ppc->cr.Set(u32(rng()));
    g_ppc->SetCarry(u32(rng()) & 1);
    g_ppc->SetXER_SO(rng() & 1);
    g_ppc->fpscr.Hex = 0;
    LR(*g_ppc) = END_PC;
    g_ppc->pc = g_ppc->npc = SQRT_FUNCTION;
  };
  const auto get_state = [] {
    SqrtState state{};
    for (u32 i = 0; i < 32; ++i)
      state.gpr[i] = g_ppc->gpr[i];
    state.ps = {g_ppc->ps[0].PS0AsU64(), g_ppc->ps[1].PS0AsU64()};
    state.cr = g_ppc->cr.Get();
    state.ca = g_ppc->GetCarry();
    state.fpscr = g_ppc->fpscr.Hex & ~u32(FPRF_MASK);
    for (u32 i = 0; i < 12; ++i)
      state.stack[i] = ReadGuest32(0x81700000 - 40 + i * 4);
    return state;
  };

  // The function itself against the interpreter.
  u32 runs = 0, done = 0, failures = 0;
  constexpr int MAX_CYCLES_OFF = 24;  // of about 900
  int max_off = 0;
  s64 sum_off = 0;
  std::mt19937_64 rng(1);
  for (u32 i = 0; i < 60000; ++i)
  {
    const u64 x = SqrtInput(rng, i);
    const std::mt19937_64 seed(rng());

    set_up(x, seed);
    u32 count = 0;
    while (g_ppc->pc != END_PC && count < 10000)
    {
      g_system->GetInterpreter().SingleStep();
      ++count;
    }
    SqrtState expected = get_state();
    expected.cycles = count;

    set_up(x, seed);
    g_ppc->downcount = 100000;
    ++runs;
    const SqrtState before = get_state();
    const bool is_done = HarnessAccess::RunSquareRoot(*g_jit, SQRT_ONE_OFFSET);
    SqrtState actual = get_state();
    actual.cycles = 100000 - g_ppc->downcount;
    const bool is_usual = (x >> 52) > 0 && (x >> 52) < 0x7ff;
    SqrtState wanted = is_usual ? expected : before;
    // (The cycles are only nearly right, see there.)
    const u32 taken = actual.cycles;
    if (is_usual)
    {
      const int off = int(actual.cycles) - int(expected.cycles);
      max_off = std::max(max_off, std::abs(off));
      sum_off += off;
      if (std::abs(off) <= MAX_CYCLES_OFF)
        actual.cycles = wanted.cycles;
    }
    else
    {
      actual.cycles = wanted.cycles = 0;
    }
    done += is_done;
    if (is_done != is_usual || memcmp(&actual, &wanted, sizeof(SqrtState)) != 0)
    {
      if (++failures <= 5)
      {
        printf("sqrt(%016llx): done %d, cycles %u/%u, cr %08x/%08x, result %016llx/%016llx\n",
               (unsigned long long)x, is_done, actual.cycles, wanted.cycles, actual.cr, wanted.cr,
               (unsigned long long)actual.ps[1], (unsigned long long)wanted.ps[1]);
        for (u32 r = 0; r < 32; ++r)
          if (actual.gpr[r] != wanted.gpr[r])
            printf("  r%u %08x, not %08x\n", r, actual.gpr[r], wanted.gpr[r]);
      }
    }

    // It also does all of its work if the slice ends meanwhile.
    if (is_done)
    {
      set_up(x, seed);
      g_ppc->downcount = 100;
      const bool did_it = HarnessAccess::RunSquareRoot(*g_jit, SQRT_ONE_OFFSET);
      SqrtState after = get_state();
      after.cycles = actual.cycles;
      failures += !did_it || g_ppc->downcount != 100 - s32(taken) ||
                  memcmp(&after, &actual, sizeof(SqrtState)) != 0;
    }
  }

  // Programs that call it over and over, run by the JIT. With short timing slices, it's late for the next event.
  // The interpreter's run says what has to come out.
  constexpr u32 INPUTS = 0x80200000;
  constexpr u32 OUTPUTS = 0x80400000;
  constexpr u32 COUNT = 4000;
  constexpr u32 PER_CALL = 16;  // words
  const u32 program[] = {
      0x3fe08020,                                     // lis r31, 0x8020
      0x3fc08040,                                     // lis r30, 0x8040
      0x3ba00000 | COUNT,                             // li r29, COUNT
      0xc83f0000,                                     // loop: lfd f1, 0(r31)
      0x48000001 | (SQRT_WRAPPER - 0x80008010),       // bl wrapper
      0xd83e0000,                                     // stfd f1, 0(r30)
      0x7f800026,                                     // mfcr r28
      0x939e0008,                                     // stw r28, 8(r30)
      0x901e000c,                                     // stw r0, 12(r30)
      0x907e0010, 0x909e0014, 0x90be0018, 0x90de001c,  // stw r3..r6
      0x90fe0020, 0x911e0024, 0x913e0028, 0x915e002c,  // stw r7..r10
      0x917e0030, 0x919e0034,                          // stw r11, r12
      0x3bff0008,                                     // addi r31, r31, 8
      0x3bde0000 | (PER_CALL * 4),                    // addi r30, r30, 64
      0x37bdffff,                                     // subic. r29, r29, 1
      0x4082ffb4,                                     // bne loop
      0x48000000 | ((END_PC - 0x8000805c) & 0x03fffffc),  // b end
  };
  const u32 old_poll_period = g_poll_period;
  for (const u32 period : {10000u, 100000u, 700u, 300u})
  {
    g_poll_period = period;
    std::vector<u32> results[2];
    u64 ticks[2];
    for (int use_jit = 0; use_jit < 2; ++use_jit)
    {
      std::mt19937_64 inputs(period);
      g_jit->ClearCache();
      set_up(0, std::mt19937_64(period));
      // (Without XER[SO], which programs don't use with compares.)
      g_ppc->cr.Set(0);
      g_ppc->xer_so_ov = 0;
      WriteGuest32(SQRT_WRAPPER, 0x48000000 | ((SQRT_FUNCTION - SQRT_WRAPPER) & 0x03fffffc));
      for (size_t i = 0; i < std::size(program); ++i)
        WriteGuest32(SQRT_PROGRAM + i * 4, program[i]);
      for (u32 i = 0; i < COUNT; ++i)
      {
        // (The default NaN's sign after infinities and NaNs is the JIT's own matter.)
        u64 x = SqrtInput(inputs, i);
        if (((x >> 52) & 0x7ff) == 0x7ff)
          x &= ~(u64{1} << 62);
        WriteGuest32(INPUTS + i * 8, u32(x >> 32));
        WriteGuest32(INPUTS + i * 8 + 4, u32(x));
      }
      g_ppc->pc = g_ppc->npc = SQRT_PROGRAM;
      g_max_ticks = g_system->GetCoreTiming().GetTicks() + 100'000'000;
      const u32 natives = HarnessAccess::GetNativeRuns(*g_jit);
      ticks[use_jit] = RunCore(use_jit != 0);
      for (u32 i = 0; i < COUNT * PER_CALL; ++i)
        results[use_jit].push_back(ReadGuest32(OUTPUTS + i * 4));
      if (use_jit)
      {
        const u32 native = HarnessAccess::GetNativeRuns(*g_jit) - natives;
        const bool is_right = !g_timeout && results[0] == results[1];
        // (Only what isn't a usual number is left to the game's own code.)
        failures += !is_right || native < COUNT * 3 / 4;
        if (getenv("SHOW"))
        {
          int shown = 0;
          for (u32 i = 0; i < results[0].size() && shown < 8; ++i)
            if (results[0][i] != results[1][i] && ++shown)
              printf("  call %u word %u: %08x, not %08x\n", i / PER_CALL, i % PER_CALL,
                     results[1][i], results[0][i]);
          printf("  timeout %d pc %08x block check %d\n", g_timeout, g_ppc->pc,
                 HarnessAccess::CheckSquareRoot(*g_jit, SQRT_FUNCTION));
        }
        printf("sqrt, slices of %u: %s, %u of %u calls done by C++, %llu ticks (interpreter %llu)\n",
               period, is_right ? "ok" : "WRONG", native, COUNT, (unsigned long long)ticks[1],
               (unsigned long long)ticks[0]);
      }
    }
  }
  g_poll_period = old_poll_period;
  printf("sqrt: %u numbers, %u done by C++, %u failures; cycles off by %d at most, %.2f on average\n",
         runs, done, failures, max_off, double(sum_off) / std::max(done, 1u));
  return failures != 0;
}
