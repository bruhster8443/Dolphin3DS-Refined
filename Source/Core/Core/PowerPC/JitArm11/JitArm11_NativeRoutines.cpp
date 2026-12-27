// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// JitArm11: runs a few functions that games spend much time in as C++, with the same results in
// registers, flags and memory, and the same number of cycles.
//
// For now that's one: the square root of the C library (fdlibm's __ieee754_sqrt), which finds its
// result bit by bit with integers. Wii Sports spends much of its time in it.

#include "Core/PowerPC/JitArm11/JitArm11.h"

#include <array>
#include <bit>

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
constexpr u32 SQRT_FIRST = 0x9421ffe0;   // stwu r1, -32(r1)
constexpr u32 SQRT_SECOND = 0xd8210008;  // stfd f1, 8(r1)
// Where it loads 1.0, from small data.
constexpr u32 SQRT_ONE_INDEX = 110;
// The instructions whose lower halves depend on where the linker has put things.
constexpr std::array<u32, 5> SQRT_LINKED{10, 21, 22, 23, SQRT_ONE_INDEX};
constexpr u32 SQRT_CHECKSUM = 0x8afe7cda;
// What the function has on the stack.
constexpr u32 SQRT_FRAME = 32;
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

  // From here on, the numbers in the comments are offsets into the function, and `cycles` counts
  // the instructions that it would have run, which take one cycle each.
  u32 cycles = 8 + 2 + 2 + 5;  // 0x00, 0x34, 0x64, 0xb8

  const u32 r3 = hx >> 20;
  u32 r0 = lx;
  u32 r6 = (hx & 0x000fffff) | 0x00100000;
  const auto double_remainder = [&r0, &r6] {
    r6 = r6 + r6 + (r0 >> 31);
    r0 += r0;
  };
  if (((r3 - 1023) & 1) != 0)
  {
    double_remainder();
    cycles += 4;  // 0xcc
  }
  double_remainder();
  cycles += 4 + 6;  // 0xdc, 0xec

  u32 r4 = 0;
  u32 r5 = 0;
  u32 r8 = 0;
  u32 r9 = 0;
  u32 r10 = 0;
  u32 r11 = 0;
  u32 r12 = 0;
  for (u32 r7 = 0x00200000; r7 != 0; r7 >>= 1)
  {
    cycles += 2 + 3 + 5;  // 0x130, 0x104, 0x11c
    r4 = r11 + r7;
    if (static_cast<s32>(r4) <= static_cast<s32>(r6))
    {
      r11 = r4 + r7;
      r6 -= r4;
      r12 += r7;
      cycles += 3;  // 0x110
    }
    r5 = r0 >> 31;
    r4 = r6 + r6;
    double_remainder();
  }
  cycles += 2 + 2;  // 0x130 (leaving), 0x138

  for (u32 r7 = 0x80000000; r7 != 0; r7 >>= 1)
  {
    cycles += 2 + 4 + 5;  // 0x1a8, 0x140, 0x194
    r8 = r9 + r7;
    r5 = r11;
    bool subtract = static_cast<s32>(r11) < static_cast<s32>(r6);
    if (!subtract)
    {
      cycles += 1;  // 0x150
      if (r11 == r6)
      {
        cycles += 2;  // 0x154
        subtract = r8 <= r0;
      }
    }
    if (subtract)
    {
      cycles += 5 + 3 + 2;  // 0x15c, 0x17c, 0x18c
      r9 = r8 + r7;
      r4 = (r8 & 0x80000000) + 0x80000000;
      if (r4 == 0)
      {
        cycles += 2;  // 0x170
        if ((r9 & 0x80000000) == 0)
        {
          r11 += 1;
          cycles += 1;  // 0x178
        }
      }
      r6 -= r5;
      if (r0 < r8)
      {
        r6 -= 1;
        cycles += 1;  // 0x188
      }
      r0 -= r8;
      r10 += r7;
    }
    r5 = r0 >> 31;
    r4 = r6 + r6;
    double_remainder();
  }
  cycles += 2 + 2;  // 0x1a8 (leaving), 0x1b0

  const bool inexact = (r6 | r0) != 0;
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
  r0 = r12 & 1;
  r4 = static_cast<u32>(static_cast<s32>(r12) >> 1) + 0x3fe00000;
  const u32 compared = r0;
  r5 = r10 >> 1;
  if (r0 == 1)
  {
    r5 |= 0x80000000;
    cycles += 1;  // 0x224
  }
  cycles += 8;  // 0x228
  r0 = std::rotl(r3 - 1023, 19) & 0xfff00000;
  r4 += r0;

  // The slice has to go on past the function: interrupts come when they would have.
  if (static_cast<s32>(cycles) >= state.downcount)
    return 0;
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
