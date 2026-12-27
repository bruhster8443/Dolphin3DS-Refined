// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// JitArm11: runs a few functions that games spend much time in as C++, with the same results in
// registers, flags and memory, and (nearly) the same number of cycles.
//
// For now that's one: the square root of the C library (fdlibm's __ieee754_sqrt), which finds its
// result bit by bit with integers. Wii Sports spends much of its time in it.
//
// Such a function always gets a block of its own: PPCAnalyzer doesn't go on into it, or callers
// would have the slow code in their blocks.

#include "Core/PowerPC/JitArm11/JitArm11.h"

#include <array>
#include <bit>
#include <cmath>

#include "Common/CommonTypes.h"
#include "Common/Hash.h"
#include "Core/PowerPC/ConditionRegister.h"
#include "Core/PowerPC/Gekko.h"
#include "Core/PowerPC/Interpreter/Interpreter_FPUtils.h"
#include "Core/PowerPC/JitArm11/JitArm11Context.h"
#include "Core/PowerPC/JitArm11/JitArm11Offsets.h"
#include "Core/PowerPC/PowerPC.h"

using namespace Arm11Gen;
using namespace JitArm11Offsets;

namespace
{
constexpr u32 SQRT_INSTRUCTIONS = 146;
constexpr u32 SQRT_SECOND = 0xd8210008;  // stfd f1, 8(r1)
// Where it loads 1.0, from small data.
constexpr u32 SQRT_ONE_INDEX = 110;
// The instructions whose lower halves depend on where the linker has put things.
constexpr std::array<u32, 5> SQRT_LINKED{10, 21, 22, 23, SQRT_ONE_INDEX};
constexpr u32 SQRT_CHECKSUM = 0x8afe7cda;
// What the function has on the stack.
constexpr u32 SQRT_FRAME = 32;

// (std::sqrt would check for negative numbers.)
double HostSquareRoot(double value)
{
#ifdef __arm__
  double result;
  __asm__("vsqrt.f64 %P0, %P1" : "=w"(result) : "w"(value));
  return result;
#else
  return std::sqrt(value);
#endif
}

u32 CountOnes(u32 value)
{
  value -= (value >> 1) & 0x55555555;
  value = (value & 0x33333333) + ((value >> 2) & 0x33333333);
  value = (value + (value >> 4)) & 0x0f0f0f0f;
  return (value * 0x01010101) >> 24;
}
}  // namespace

bool JitArm11::IsSquareRoot(u32 address, UGeckoInstruction first) const
{
  if (first.hex != SQRT_FIRST || !m_native_sqrt) [[likely]]
    return false;
  const auto second = analyzer.ReadInstruction(address + sizeof(u32));
  if (!second.valid || second.hex != SQRT_SECOND)
    return false;
  std::array<u32, SQRT_INSTRUCTIONS> words;
  for (u32 i = 0; i < SQRT_INSTRUCTIONS; ++i)
  {
    const auto result = analyzer.ReadInstruction(address + i * sizeof(u32));
    if (!result.valid)
      return false;
    words[i] = result.hex;
  }
  for (const u32 i : SQRT_LINKED)
    words[i] &= 0xffff0000;
  return Common::ComputeCRC32(reinterpret_cast<const u8*>(words.data()),
                              words.size() * sizeof(u32)) == SQRT_CHECKSUM;
}

// At the start of the function. If C++ has done all of it, the block returns. If not, its code
// goes on as usual.
void JitArm11::CompileNativeRoutine()
{
  if (m_is_compatible || !CanUseFastMemory() || !IsFPUOn() || IsDebuggingEnabled() ||
      (m_ppc_state.feature_flags & FEATURE_FLAG_PERFMON) != 0 ||
      !IsSquareRoot(js.blockStart, m_code_buffer[0].inst))
  {
    return;
  }
  // If something else comes to the place of the function, the block has to go.
  constexpr u32 SIZE = SQRT_INSTRUCTIONS * sizeof(u32);
  const auto begin = m_mmu.JitCache_TranslateAddress(js.blockStart);
  const auto last = m_mmu.JitCache_TranslateAddress(js.blockStart + SIZE - sizeof(u32));
  if (!begin.valid || !last.valid || last.address - begin.address != SIZE - sizeof(u32))
    return;
  code_block.m_physical_addresses.insert(begin.address, begin.address + SIZE);

  const UGeckoInstruction load_one =
      analyzer.ReadInstruction(js.blockStart + SQRT_ONE_INDEX * sizeof(u32)).hex;
  LDR(R0, PPC_REG, CTX_OFF(jit));
  MOVI2R(R1, static_cast<u32>(s32{load_one.SIMM_16}));
  SETEND(false);
  STR(DOWNCOUNT_REG, PPC_REG, PPCSTATE_OFF(downcount));
  QuickCall(reinterpret_cast<const void*>(&JitArm11::RunSquareRoot));
  LDR(DOWNCOUNT_REG, PPC_REG, PPCSTATE_OFF(downcount));
  CMP(R0, Operand2::Imm(0));
  SETEND(true);
  const FixupBranch not_done = B(CC_EQ);
  EmitReturnExit(m_regs, 0, LIVE_ALL);
  SetJumpTarget(not_done);
}

// Does the whole function for a positive, normal number, which is what games nearly always ask for.
// Returns 0, without having changed anything, for everything else.
u32 JitArm11::RunSquareRoot(JitArm11* jit, s32 one_offset)
{
  PowerPC::PowerPCState& state = jit->m_ppc_state;
  auto& gpr = state.gpr;

  const u64 x = state.ps[1].PS0AsU64();
  const u32 hx = static_cast<u32>(x >> 32);
  const u32 lx = static_cast<u32>(x);
  if (hx - 0x00100000 >= 0x7ff00000 - 0x00100000)
    return 0;

  const u32 sp = gpr[1];
  const u32 frame = sp - SQRT_FRAME;
  if ((sp & 3) != 0)
    return 0;
  const u32 host_frame = jit->HostAddress(frame);
  if (host_frame == 0 || jit->HostAddress(sp - 4) != host_frame + SQRT_FRAME - 4)
    return 0;
  const u32 one_address = gpr[2] + one_offset;
  if ((one_address & 3) != 0)
    return 0;
  const u32 host_one = jit->HostAddress(one_address);
  if (host_one == 0 || jit->HostAddress(one_address + 4) != host_one + 4)
    return 0;
  const auto* const one = reinterpret_cast<const PowerPC::BigEndian<u32>*>(uintptr_t{host_one});
  if (static_cast<u32>(one[0]) != 0x3ff00000 || static_cast<u32>(one[1]) != 0)
    return 0;

  // The function finds a root of 54 bits, one after the other: 22 of them in r12 (from 1 to 2 in
  // fixed point), and then 32 in r10. What it leaves in the registers follows from that root and
  // from what remains.
  const u32 r3 = hx >> 20;
  const u32 is_odd = (r3 - 1023) & 1;
  const u64 mantissa = ((x & 0x000fffffffffffff) | 0x0010000000000000) << is_odd;
  // The CPU's root has 53 bits, rounded in one way or another. The remainder says if the one of 54
  // bits is next to it. It's far smaller than 2^63, so the lowest 64 bits are enough for it.
  u64 root = ((std::bit_cast<u64>(HostSquareRoot(std::bit_cast<double>(x))) & 0x000fffffffffffff) |
              0x0010000000000000)
             << 1;
  s64 remainder = static_cast<s64>((mantissa << 54) - root * root);
  while (remainder < 0)
  {
    remainder += static_cast<s64>(2 * root - 1);
    --root;
  }
  while (remainder > static_cast<s64>(2 * root))
  {
    remainder -= static_cast<s64>(2 * root + 1);
    ++root;
  }

  u32 r12 = static_cast<u32>(root >> 32);
  u32 r10 = static_cast<u32>(root);
  const u32 r6 = static_cast<u32>(static_cast<u64>(remainder) >> 31);
  const u32 r9 = static_cast<u32>(root << 1);
  const u32 r11 = static_cast<u32>(root >> 31);
  const u32 r8 = static_cast<u32>((root & ~u64{1}) << 1) + 1;

  // How many cycles the function takes: the instructions that it would have run, one cycle each.
  // (The numbers in the comments are offsets into it.) The only thing that's not exact is how
  // often a subtraction in the second loop borrows, which would need the loop: every other time.
  // Then there are the comparisons of its first words that end in a draw, but those are rare.
  const u32 first_ones = CountOnes(r12);
  const u32 second_ones = CountOnes(r10);
  u32 cycles = 8 + 2 + 2 + 5 + 4 * is_odd + 4 + 6;       // 0x00 to 0xec
  cycles += 22 * (2 + 3 + 5) + 3 * first_ones + 2 + 2;   // 0x104 to 0x138
  cycles += 32 * (2 + 4 + 5 + 1) + 9 * second_ones + 4;  // 0x140 to 0x1b0
  cycles += second_ones / 2;                             // 0x188
  if ((r10 & 0x80000000) != 0)
    cycles += 3;  // 0x170, 0x178
  if ((r10 & 0x40000000) != 0)
    cycles += 2 * CountOnes(r10 & 0x3fffffff);  // 0x170

  const bool inexact = remainder != 0;
  if (inexact)
  {
    cycles += 5;  // 0x1b8
    cycles += 4;  // 0x1cc
    if (r10 == 0xffffffff)
    {
      r10 = 0;
      r12 += 1;
      cycles += 3;  // 0x1dc
    }
    else
    {
      r10 += r10 & 1;
      cycles += 2 + 2;  // 0x1e8, 0x204
    }
  }
  cycles += 6;  // 0x20c
  u32 r0 = r12 & 1;
  u32 r4 = static_cast<u32>(static_cast<s32>(r12) >> 1) + 0x3fe00000;
  const u32 compared = r0;
  u32 r5 = r10 >> 1;
  if (r0 == 1)
  {
    r5 |= 0x80000000;
    cycles += 1;  // 0x224
  }
  cycles += 8;  // 0x228
  r0 = std::rotl(r3 - 1023, 19) & 0xfff00000;
  r4 += r0;

  // If the slice ends meanwhile, that's noticed when the function returns, as for any long block:
  // events are up to 1000 cycles late then, which CoreTiming makes up for.
  state.downcount -= cycles;

  auto* const stack = reinterpret_cast<PowerPC::BigEndian<u32>*>(uintptr_t{host_frame});
  stack[0] = sp;
  stack[2] = hx;
  stack[3] = lx;
  stack[4] = r4;
  stack[5] = r5;

  gpr[0] = r0;
  gpr[3] = r3;
  gpr[4] = r4;
  gpr[5] = r5;
  gpr[6] = r6;
  gpr[7] = 0;
  gpr[8] = r8;
  gpr[9] = r9;
  gpr[10] = r10;
  gpr[11] = r11;
  gpr[12] = r12;
  state.SetCarry(0);

  const u32 so = state.GetXER_SO() ? u32{PowerPC::CR_SO} : 0;
  state.cr.SetField(0, (compared == 0 ? u32{PowerPC::CR_LT} : u32{PowerPC::CR_EQ}) | so);
  state.cr.SetField(1, u32{PowerPC::CR_GT} | so);

  if (inexact)
  {
    state.ps[0].SetPS0(u64{0x3ff0000000000000});
    if (jit->m_fprf)
    {
      state.fpscr.FPRF =
          (state.fpscr.FPRF & ~FPCC_MASK) | static_cast<u32>(FPCC::FE);
    }
  }
  state.ps[1].SetPS0((u64{r4} << 32) | r5);

  ++jit->m_num_native_routines;
  return 1;
}
