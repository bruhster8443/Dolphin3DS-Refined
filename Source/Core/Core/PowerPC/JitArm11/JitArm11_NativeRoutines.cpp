// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// JitArm11: runs a few functions that games spend much time in as C++, with the same results in
// registers, flags and memory, and (nearly) the same number of cycles.
//
// - The square root of the C library (fdlibm's __ieee754_sqrt), which finds its result bit by bit with
//   integers. Wii Sports spends much of its time in it.
// - From the physics of Wii Sports, which more than half of the time goes to in bowling: what makes
//   the axes of a rotation perpendicular again, and what an impulse of a collision (with friction)
//   does to a body. Of these, only what functions have to leave as it is comes out the same: neither
//   the registers that they may change nor their old stack frames.
//
// Such a function always gets a block of its own: PPCAnalyzer doesn't go on into it, or callers
// would have the slow code in their blocks.

#include "Core/PowerPC/JitArm11/JitArm11.h"

#include <algorithm>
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
#include "Core/PowerPC/PPCAnalyst.h"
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

// What the function finds for a positive, normal number, and how long it takes.
struct SquareRoot
{
  u64 root;       // of 54 bits, not rounded
  s64 remainder;  // zero if the root is exact
  u32 r12;        // the root as the function rounds it: the higher half
  u32 r10;        // and the lower one
  u32 cycles;
};

SquareRoot FindSquareRoot(u64 x)
{
  // The function finds a root of 54 bits, one after the other: 22 of them in r12 (from 1 to 2 in
  // fixed point), and then 32 in r10. What it leaves in the registers follows from that root and
  // from what remains.
  const u32 r3 = static_cast<u32>(x >> 52);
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

  if (remainder != 0)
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
  if ((r12 & 1) == 1)
    cycles += 1;  // 0x224
  cycles += 8;    // 0x228
  return {root, remainder, r12, r10, cycles};
}
}  // namespace

bool JitArm11::IsSquareRoot(u32 address, UGeckoInstruction first) const
{
  if (first.hex != SQRT_FIRST || !m_native_sqrt) [[likely]]
    return false;
  return HasSquareRootCode(address);
}

bool JitArm11::HasSquareRootCode(u32 address) const
{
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

namespace
{
constexpr u32 ROTATION_INSTRUCTIONS = 155;
constexpr u32 ROTATION_CHECKSUM = 0x5e9290b3;
constexpr u32 NORMALIZE_INSTRUCTIONS = 17;
constexpr u32 NORMALIZE_CHECKSUM = 0x96c9f4cd;
// Where the constants get loaded from small data, and the calls.
constexpr u32 ROTATION_LIMIT_INDEX = 15;
constexpr u32 ROTATION_ONE_INDEX = 18;
constexpr u32 ROTATION_HALF_INDEX = 19;
constexpr std::array<u32, 3> ROTATION_NORMALIZE_CALLS{22, 25, 28};
constexpr std::array<u32, 3> ROTATION_SQRT_CALLS{68, 92, 117};
constexpr u32 NORMALIZE_HALF_INDEX = 3;
constexpr u32 NORMALIZE_THREE_INDEX = 4;

// Without what depends on where the linker has put things.
template <u32 COUNT>
bool HasChecksum(const PPCAnalyst::PPCAnalyzer& analyzer, u32 address, u32 checksum)
{
  std::array<u32, COUNT> words;
  for (u32 i = 0; i < COUNT; ++i)
  {
    const auto result = analyzer.ReadInstruction(address + i * sizeof(u32));
    if (!result.valid)
      return false;
    const UGeckoInstruction inst = result.hex;
    words[i] = inst.hex;
    if (inst.OPCD == 18)  // bl
      words[i] &= 0xfc000003;
    else if (inst.OPCD == 48 && inst.RA == 2)  // lfs from small data
      words[i] &= 0xffff0000;
  }
  return Common::ComputeCRC32(reinterpret_cast<const u8*>(words.data()),
                              words.size() * sizeof(u32)) == checksum;
}

// Where the b or bl at this address leads.
u32 GetBranchTarget(const PPCAnalyst::PPCAnalyzer& analyzer, u32 address)
{
  const auto result = analyzer.ReadInstruction(address);
  const UGeckoInstruction inst = result.hex;
  if (!result.valid || inst.OPCD != 18 || inst.AA)
    return 0;
  return address + static_cast<u32>(SignExt26(inst.LI << 2));
}
}  // namespace

bool JitArm11::IsRotation(u32 address, UGeckoInstruction first) const
{
  if (first.hex != ROTATION_FIRST || !m_native_physics) [[likely]]
    return false;
  if (!HasChecksum<ROTATION_INSTRUCTIONS>(analyzer, address, ROTATION_CHECKSUM))
    return false;
  const auto get_target = [&](u32 index) {
    return GetBranchTarget(analyzer, address + index * sizeof(u32));
  };
  const u32 normalize = get_target(ROTATION_NORMALIZE_CALLS[0]);
  const u32 wrapper = get_target(ROTATION_SQRT_CALLS[0]);
  for (u32 i = 1; i < 3; ++i)
  {
    if (get_target(ROTATION_NORMALIZE_CALLS[i]) != normalize ||
        get_target(ROTATION_SQRT_CALLS[i]) != wrapper)
    {
      return false;
    }
  }
  // sqrt() only jumps to __ieee754_sqrt().
  return HasChecksum<NORMALIZE_INSTRUCTIONS>(analyzer, normalize, NORMALIZE_CHECKSUM) &&
         HasSquareRootCode(GetBranchTarget(analyzer, wrapper));
}

namespace
{
constexpr u32 IMPULSE_INSTRUCTIONS = 192;
constexpr u32 IMPULSE_CHECKSUM = 0xc7e60d90;
// What it calls: what turns the body faster or slower, what limits its speed, what finds how an
// impulse at a point works, and the compiler's functions that save and restore registers.
constexpr u32 APPLY_INSTRUCTIONS = 246;
constexpr u32 APPLY_CHECKSUM = 0xec56d9e3;
constexpr u32 LIMIT_INSTRUCTIONS = 31;
constexpr u32 LIMIT_CHECKSUM = 0x2584ed81;
constexpr u32 RESPONSE_INSTRUCTIONS = 174;
constexpr u32 RESPONSE_CHECKSUM = 0xea3db4c1;
constexpr u32 SAVE_INSTRUCTIONS = 6;
constexpr u32 SAVE_CHECKSUM = 0x8c15224d;
constexpr u32 RESTORE_CHECKSUM = 0xa887daf5;
// Where the calls are.
constexpr u32 IMPULSE_SAVE_CALL = 12;
constexpr std::array<u32, 3> IMPULSE_SQRT_CALLS{39, 90, 128};
constexpr std::array<u32, 2> IMPULSE_LIMIT_CALLS{99, 124};
constexpr u32 IMPULSE_APPLY_CALL = 177;
constexpr u32 IMPULSE_RESTORE_CALL = 187;
constexpr u32 APPLY_RESPONSE_CALL = 27;
constexpr std::array<u32, 2> RESPONSE_SQRT_CALLS{36, 93};
// Where the constants get loaded from small data.
constexpr u32 IMPULSE_ONE_INDEX = 13;
constexpr u32 IMPULSE_ZERO_INDEX = 17;
constexpr u32 IMPULSE_SCALE_INDEX = 29;
constexpr u32 IMPULSE_SHORT_INDEX = 41;
constexpr u32 IMPULSE_SLIDE_INDEX = 50;
}  // namespace

bool JitArm11::IsImpulse(u32 address, UGeckoInstruction first) const
{
  if (first.hex != IMPULSE_FIRST || !m_native_physics) [[likely]]
    return false;
  if (!HasChecksum<IMPULSE_INSTRUCTIONS>(analyzer, address, IMPULSE_CHECKSUM))
    return false;
  const auto get_target = [&](u32 function, u32 index) {
    return GetBranchTarget(analyzer, function + index * sizeof(u32));
  };
  const u32 wrapper = get_target(address, IMPULSE_SQRT_CALLS[0]);
  const u32 limit = get_target(address, IMPULSE_LIMIT_CALLS[0]);
  const u32 apply = get_target(address, IMPULSE_APPLY_CALL);
  const u32 response = get_target(apply, APPLY_RESPONSE_CALL);
  if (get_target(address, IMPULSE_SQRT_CALLS[1]) != wrapper ||
      get_target(address, IMPULSE_SQRT_CALLS[2]) != wrapper ||
      get_target(response, RESPONSE_SQRT_CALLS[0]) != wrapper ||
      get_target(response, RESPONSE_SQRT_CALLS[1]) != wrapper ||
      get_target(address, IMPULSE_LIMIT_CALLS[1]) != limit)
  {
    return false;
  }
  return HasChecksum<APPLY_INSTRUCTIONS>(analyzer, apply, APPLY_CHECKSUM) &&
         HasChecksum<LIMIT_INSTRUCTIONS>(analyzer, limit, LIMIT_CHECKSUM) &&
         HasChecksum<RESPONSE_INSTRUCTIONS>(analyzer, response, RESPONSE_CHECKSUM) &&
         HasChecksum<SAVE_INSTRUCTIONS>(analyzer, get_target(address, IMPULSE_SAVE_CALL),
                                        SAVE_CHECKSUM) &&
         HasChecksum<SAVE_INSTRUCTIONS>(analyzer, get_target(address, IMPULSE_RESTORE_CALL),
                                        RESTORE_CHECKSUM) &&
         HasSquareRootCode(GetBranchTarget(analyzer, wrapper));
}

bool JitArm11::AddImpulseCode(u32 address)
{
  const auto get_target = [&](u32 function, u32 index) {
    return GetBranchTarget(analyzer, function + index * sizeof(u32));
  };
  const u32 wrapper = get_target(address, IMPULSE_SQRT_CALLS[0]);
  const u32 apply = get_target(address, IMPULSE_APPLY_CALL);
  return AddNativeCode(address, IMPULSE_INSTRUCTIONS) &&
         AddNativeCode(apply, APPLY_INSTRUCTIONS) &&
         AddNativeCode(get_target(address, IMPULSE_LIMIT_CALLS[0]), LIMIT_INSTRUCTIONS) &&
         AddNativeCode(get_target(apply, APPLY_RESPONSE_CALL), RESPONSE_INSTRUCTIONS) &&
         AddNativeCode(get_target(address, IMPULSE_SAVE_CALL), SAVE_INSTRUCTIONS) &&
         AddNativeCode(get_target(address, IMPULSE_RESTORE_CALL), SAVE_INSTRUCTIONS) &&
         AddNativeCode(wrapper, 1) &&
         AddNativeCode(GetBranchTarget(analyzer, wrapper), SQRT_INSTRUCTIONS);
}

bool JitArm11::AddNativeCode(u32 address, u32 num_instructions)
{
  const u32 size = num_instructions * sizeof(u32);
  const auto begin = m_mmu.JitCache_TranslateAddress(address);
  const auto last = m_mmu.JitCache_TranslateAddress(address + size - sizeof(u32));
  if (!begin.valid || !last.valid || last.address - begin.address != size - sizeof(u32))
    return false;
  code_block.m_physical_addresses.insert(begin.address, begin.address + size);
  return true;
}

// At the start of the function. If C++ has done all of it, the block returns. If not, its code
// goes on as usual.
void JitArm11::CompileNativeRoutine()
{
  if (m_is_compatible || !CanUseFastMemory() || !IsFPUOn() || IsDebuggingEnabled() ||
      (m_ppc_state.feature_flags & FEATURE_FLAG_PERFMON) != 0)
  {
    return;
  }
  const u32 function = js.blockStart;
  const void* routine;
  u32 argument;
  if (IsSquareRoot(function, m_code_buffer[0].inst))
  {
    if (!AddNativeCode(function, SQRT_INSTRUCTIONS))
      return;
    const UGeckoInstruction load_one =
        analyzer.ReadInstruction(function + SQRT_ONE_INDEX * sizeof(u32)).hex;
    routine = reinterpret_cast<const void*>(&JitArm11::RunSquareRoot);
    argument = static_cast<u32>(s32{load_one.SIMM_16});
  }
  else if (!m_accurate_fmadds && !m_fprf && IsRotation(function, m_code_buffer[0].inst))
  {
    const u32 normalize =
        GetBranchTarget(analyzer, function + ROTATION_NORMALIZE_CALLS[0] * sizeof(u32));
    const u32 wrapper =
        GetBranchTarget(analyzer, function + ROTATION_SQRT_CALLS[0] * sizeof(u32));
    if (!AddNativeCode(function, ROTATION_INSTRUCTIONS) ||
        !AddNativeCode(normalize, NORMALIZE_INSTRUCTIONS) || !AddNativeCode(wrapper, 1) ||
        !AddNativeCode(GetBranchTarget(analyzer, wrapper), SQRT_INSTRUCTIONS))
    {
      return;
    }
    routine = reinterpret_cast<const void*>(&JitArm11::RunRotation);
    argument = function;
  }
  else if (!m_accurate_fmadds && !m_fprf && IsImpulse(function, m_code_buffer[0].inst))
  {
    if (!AddImpulseCode(function))
      return;
    routine = reinterpret_cast<const void*>(&JitArm11::RunImpulse);
    argument = function;
  }
  else
  {
    return;
  }

  LDR(R0, PPC_REG, CTX_OFF(jit));
  MOVI2R(R1, argument);
  SETEND(false);
  STR(DOWNCOUNT_REG, PPC_REG, PPCSTATE_OFF(downcount));
  QuickCall(routine);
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

  const SquareRoot result = FindSquareRoot(x);
  const u32 r3 = hx >> 20;
  const u64 root = result.root;
  const u32 r6 = static_cast<u32>(static_cast<u64>(result.remainder) >> 31);
  const u32 r9 = static_cast<u32>(root << 1);
  const u32 r11 = static_cast<u32>(root >> 31);
  const u32 r8 = static_cast<u32>((root & ~u64{1}) << 1) + 1;
  const u32 r10 = result.r10;
  const u32 r12 = result.r12;
  const u32 cycles = result.cycles;

  const bool inexact = result.remainder != 0;
  u32 r0 = r12 & 1;
  u32 r4 = static_cast<u32>(static_cast<s32>(r12) >> 1) + 0x3fe00000;
  const u32 compared = r0;
  u32 r5 = r10 >> 1;
  if (r0 == 1)
    r5 |= 0x80000000;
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

namespace
{
using Vector = std::array<float, 3>;

float HostSquareRoot(float value)
{
#ifdef __arm__
  float result;
  __asm__("vsqrt.f32 %0, %1" : "=t"(result) : "t"(value));
  return result;
#else
  return std::sqrt(value);
#endif
}

// Positive, and neither infinite nor too small for the usual form of a single.
bool IsUsual(float value)
{
  return std::bit_cast<u32>(value) - 0x00800000 < 0x7f800000 - 0x00800000;
}

// The products are rounded before the sums, as in the code that the JIT makes of multiply-adds.
Vector Cross(const Vector& a, const Vector& b)
{
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

float SquaredLength(const Vector& v)
{
  return v[2] * v[2] + (v[0] * v[0] + v[1] * v[1]);
}

// With the CPU's estimate of 1/sqrt(x), and one step to make it better.
bool Normalize(Vector* v, float half, float three)
{
  const float squared = ((*v)[2] * (*v)[2] + (*v)[0] * (*v)[0]) + (*v)[1] * (*v)[1];
  if (!IsUsual(squared))
    return false;
  // This has more bits than a single.
  const double estimate = Common::ApproximateReciprocalSquareRoot(static_cast<double>(squared));
  const float estimate_squared = static_cast<float>(estimate * Force25Bit(estimate));
  const float estimate_half = static_cast<float>(estimate * static_cast<double>(half));
  const float factor = -(estimate_squared * squared - three) * estimate_half;
  for (float& value : *v)
    value *= factor;
  return true;
}
}  // namespace

namespace
{
// The game's square root takes longer or shorter, which depends on each bit of its result. That's
// exact here for the 16 singles below 1, 1 itself and the 15 above it, as nearly all lengths are
// that once the axes are right. For others, it's the average.
constexpr std::array<u16, 32> SQRT_CYCLES_NEAR_ONE{
    1089, 970, 989, 1030, 1064, 973, 1002, 1054,
    1088, 984, 1003, 1045, 1080, 1006, 1025, 1081,
    656, 906, 897, 954, 931, 900, 900, 955,
    921, 891, 882, 924, 924, 894, 894, 948,
};
constexpr u32 SQRT_CYCLES = 872;
constexpr u32 SQRT_CYCLES_BELOW_ONE = 960;

u32 GetSquareRootCycles(float value)
{
  constexpr u32 ONE = 0x3f800000;
  const u32 bits = std::bit_cast<u32>(value);
  if (const u32 index = bits - (ONE - 16); index < SQRT_CYCLES_NEAR_ONE.size())
    return SQRT_CYCLES_NEAR_ONE[index];
  // (Down to about 0.9999.)
  return ONE - bits < 2048 ? SQRT_CYCLES_BELOW_ONE : SQRT_CYCLES;
}
}  // namespace

// Makes the three axes of a rotation as long as they should be and perpendicular to each other: each
// moves halfway to what the other two say that it should be, until they hardly change any more.
// Returns 0, without having changed anything, if one of the numbers isn't a usual one.
u32 JitArm11::RunRotation(JitArm11* jit, u32 function)
{
  PowerPC::PowerPCState& state = jit->m_ppc_state;
  constexpr u32 AXES_OFFSET = 92;
  constexpr u32 AXES_SIZE = 9 * sizeof(u32);
  const u32 axes_address = state.gpr[3] + AXES_OFFSET;
  const u32 host_axes = jit->HostAddress(axes_address);
  if ((axes_address & 3) != 0 || host_axes == 0 ||
      jit->HostAddress(axes_address + AXES_SIZE - 4) != host_axes + AXES_SIZE - 4)
  {
    return 0;
  }

  // What the instruction at an address in the function loads from small data. (The block would be
  // gone if that code had changed.)
  bool ok = true;
  const auto read = [&](u32 address) -> u32 {
    const u32 host = jit->HostAddress(address);
    if (host == 0 || (address & 3) != 0)
    {
      ok = false;
      return 0;
    }
    return *reinterpret_cast<const PowerPC::BigEndian<u32>*>(uintptr_t{host});
  };
  const auto read_constant = [&](u32 code, u32 index) {
    const u32 offset = static_cast<u32>(s32{static_cast<s16>(read(code + index * sizeof(u32)))});
    return std::bit_cast<float>(ok ? read(state.gpr[2] + offset) : 0);
  };
  const u32 call = function + ROTATION_NORMALIZE_CALLS[0] * sizeof(u32);
  const u32 normalize = call + static_cast<u32>(SignExt26(read(call) & 0x03fffffc));
  const float limit = read_constant(function, ROTATION_LIMIT_INDEX);
  const float one = read_constant(function, ROTATION_ONE_INDEX);
  const float half = read_constant(function, ROTATION_HALF_INDEX);
  const float normalize_half = read_constant(normalize, NORMALIZE_HALF_INDEX);
  const float normalize_three = read_constant(normalize, NORMALIZE_THREE_INDEX);
  if (!ok)
    return 0;

  auto* const memory = reinterpret_cast<PowerPC::BigEndian<u32>*>(uintptr_t{host_axes});
  std::array<Vector, 3> axes;
  for (u32 i = 0; i < 9; ++i)
    axes[i / 3][i % 3] = std::bit_cast<float>(static_cast<u32>(memory[i]));

  // One cycle for each instruction, but 17 for a division.
  constexpr u32 CYCLES = 20 + 17;
  constexpr u32 CYCLES_PER_ROUND = 118 + 3 * 16 + 3 * NORMALIZE_INSTRUCTIONS + 3;
  constexpr u32 MAX_ROUNDS = 16;
  u32 cycles = CYCLES;
  float sum;
  u32 round = 0;
  do
  {
    if (++round > MAX_ROUNDS)
      return 0;
    for (Vector& axis : axes)
    {
      if (!Normalize(&axis, normalize_half, normalize_three))
        return 0;
    }
    const std::array<Vector, 3> targets = {Cross(axes[1], axes[2]), Cross(axes[2], axes[0]),
                                           Cross(axes[0], axes[1])};
    sum = 0;
    for (u32 i = 0; i < 3; ++i)
    {
      const float squared = SquaredLength(targets[i]);
      if (!IsUsual(squared))
        return 0;
      const float length = HostSquareRoot(squared);
      const float factor = one / length;
      for (u32 k = 0; k < 3; ++k)
        axes[i][k] = half * (factor * targets[i][k] + axes[i][k]);
      sum = i == 0 ? length : sum + length;
      cycles += GetSquareRootCycles(squared);
    }
    cycles += CYCLES_PER_ROUND;
  } while (sum < limit);

  for (u32 i = 0; i < 9; ++i)
    memory[i] = std::bit_cast<u32>(axes[i / 3][i % 3]);
  // (Events may be late then, see above.)
  state.downcount -= cycles;
  ++jit->m_num_native_rotations;
  return 1;
}

namespace
{
// One cycle for each instruction, but 17 for a division and 2 for mtlr. Not counted here are the
// square roots, and what's skipped.
namespace ImpulseCycles
{
constexpr u32 ENTRY = 56 + SAVE_INSTRUCTIONS;  // up to the length of the direction
constexpr u32 TOO_SHORT = 5;
constexpr u32 SPLIT = 59;        // the parts of the arm along and across the direction
constexpr u32 NO_SLIDE = 2;      // (nothing across)
constexpr u32 SLIDE = 2;         // and the square root
constexpr u32 COMPARE = 3;
constexpr u32 ALONG = 2;         // nothing across, so the impulse is taken as it is
constexpr u32 ALONG_LIMIT = 4;
constexpr u32 FACTOR = 4;
constexpr u32 FACTOR_POSITIVE = 2;
constexpr u32 FACTOR_ABOVE_ONE = 1;
constexpr u32 SCALE = 14;
constexpr u32 SCALE_LIMIT = 3;
constexpr u32 TURNS = 2;
constexpr u32 TURN = 67;
constexpr u32 APPLY = 259;
constexpr u32 RESPONSE_HEAD = 41;
constexpr u32 RESPONSE_NONE = 20;
constexpr u32 RESPONSE = 127;
constexpr u32 RESPONSE_END = 19;
constexpr u32 END = 15 + SAVE_INSTRUCTIONS;
}  // namespace ImpulseCycles

// What the game's sqrt() returns, as a single, and how long it takes: its jump to
// __ieee754_sqrt() and that one. The argument has to be positive or zero, and usual.
struct Root
{
  float value;
  u32 cycles;
};

Root GameSquareRoot(float x)
{
  if (x == 0)
    return {x, 1 + 16};
  // (A single's root, rounded to a double and then to a single, is as if it were rounded once.)
  return {HostSquareRoot(x),
          1 + FindSquareRoot(std::bit_cast<u64>(static_cast<double>(x))).cycles};
}

// A body of the game: the words of its object that the functions use.
struct Body
{
  static constexpr u32 SIZE = 248;
  PowerPC::BigEndian<u32>* memory;
  std::array<float, SIZE / 4> values;

  float& At(u32 offset) { return values[offset / 4]; }
  Vector Get(u32 offset) const
  {
    return {values[offset / 4], values[offset / 4 + 1], values[offset / 4 + 2]};
  }

  // Keeps the lowest of the values at one place and the highest at another, as the game does it.
  u32 Keep(u32 lowest, u32 highest, float value)
  {
    if (value < At(lowest))
    {
      At(lowest) = value;
      return 2;
    }
    if (value > At(highest))
    {
      At(highest) = value;
      return 4;
    }
    return 3;
  }

  // What limits the speed: its cycles.
  u32 Limit(const Vector& v)
  {
    u32 cycles = 0;
    for (u32 i = 0; i < 3; ++i)
    {
      const u32 lowest = 64 + 4 * i;
      const u32 highest = 76 + 4 * i;
      cycles += 4;
      if (v[i] < At(lowest))
      {
        At(lowest) = v[i];
        cycles += 2;
      }
      else
      {
        const bool is_above = v[i] > At(highest);
        if (is_above)
          At(highest) = v[i];
        // (The last one returns here.)
        cycles += i < 2 ? (is_above ? 4 : 3) : (is_above ? 5 : 3);
      }
    }
    return cycles;
  }
};

float Dot(const Vector& a, const Vector& b)
{
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

// How an impulse in direction d at the point u from the middle of a body works: the three rows of a
// matrix. Returns false if the numbers are too unusual for that.
bool FindResponse(const Vector& u, const Vector& d, float zero, float one,
                  std::array<Vector, 3>* rows, u32* cycles)
{
  namespace C = ImpulseCycles;
  const float squared = d[2] * d[2] + (d[0] * d[0] + d[1] * d[1]);
  if (!(squared == 0 || IsUsual(squared)))
    return false;
  const Root length = GameSquareRoot(squared);
  *cycles += C::RESPONSE_HEAD + length.cycles + C::RESPONSE_END;
  if (length.value == zero)
  {
    *rows = {Vector{one, zero, zero}, Vector{zero, one, zero}, Vector{zero, zero, one}};
    *cycles += C::RESPONSE_NONE;
    return true;
  }
  const float scale = one / length.value;
  const float a = d[0] * scale;
  const float b = d[1] * scale;
  const float c = d[2] * scale;
  // The cross product of u and the normalized direction.
  const float cx = u[1] * c - u[2] * b;
  const float cy = u[2] * a - u[0] * c;
  const float cz = u[0] * b - u[1] * a;
  const float s0 = u[0] + d[0];
  const float s1 = u[1] + d[1];
  const float s2 = u[2] + d[2];
  const float s_squared = s2 * s2 + (s0 * s0 + s1 * s1);
  if (!IsUsual(s_squared))
    return false;
  const Root s_length = GameSquareRoot(s_squared);
  *cycles += C::RESPONSE + s_length.cycles;
  const float inverse = one / s_length.value;
  const float h = inverse * (s2 * u[2] + (s0 * u[0] + s1 * u[1]));
  const float g = inverse * (s2 * c + (s0 * a + s1 * b));
  const float xx = cx * cx + h * (u[0] * u[0] + a * a);
  const float yy = cy * cy + h * (u[1] * u[1] + b * b);
  const float zz = cz * cz + h * (u[2] * u[2] + c * c);
  const float xy = cx * cy + h * (u[0] * u[1] + a * b);
  const float yz = cy * cz + h * (u[1] * u[2] + b * c);
  const float xz = cx * cz + h * (u[0] * u[2] + a * c);
  const float gx = cx * g;
  const float gy = cy * g;
  const float gz = cz * g;
  *rows = {Vector{xx, xy + gz, xz - gy}, Vector{xy - gz, yy, yz + gx},
           Vector{xz + gy, yz - gx, zz}};
  return true;
}

// The impulse turns the body: how far each of its axes (at 92) goes along the others, of which the
// lowest and highest get kept.
bool Turn(Body* body, const Vector& u, const Vector& d, float zero, float one, u32* cycles)
{
  std::array<Vector, 3> rows;
  if (!FindResponse(u, d, zero, one, &rows, cycles))
    return false;
  *cycles += ImpulseCycles::APPLY;
  for (u32 i = 0; i < 3; ++i)
  {
    const Vector axis = body->Get(92 + 12 * i);
    Vector change;
    for (u32 k = 0; k < 3; ++k)
      change[k] = (rows[2][k] * axis[2] + (rows[0][k] * axis[0] + rows[1][k] * axis[1])) - axis[k];
    const float along =
        change[2] * axis[2] + (change[1] * axis[1] + (change[0] * axis[0] + one));
    const float inverse = one / along;
    for (u32 n = 0; n < 2; ++n)
    {
      // The next axis, and the one after it.
      const Vector other = body->Get(92 + 12 * ((i + 1 + n) % 3));
      *cycles += body->Keep(164 + 24 * i + 4 * n, 176 + 24 * i + 4 * n,
                            inverse * Dot(change, other));
    }
  }
  return true;
}
}  // namespace

// What an impulse of a collision does to a body: it changes the speed of its middle, as far as the
// impulse goes towards the middle and by friction, and how it turns. r3 is the body, r4 the point
// where the impulse is, r5 the impulse, r6 and r7 say which of the two it changes, and f1 is the
// friction (the body's own if it's negative).
// Returns 0, without having changed anything, if something isn't usual.
u32 JitArm11::RunImpulse(JitArm11* jit, u32 function)
{
  namespace C = ImpulseCycles;
  PowerPC::PowerPCState& state = jit->m_ppc_state;
  // The most that this takes from the stack, with what it calls.
  constexpr u32 STACK_SIZE = 640;

  // The functions load their pairs of numbers as floats.
  if ((state.spr[SPR_GQR0] & 0x00070007) != 0)
    return 0;

  const auto host_range = [jit](u32 address, u32 size) -> PowerPC::BigEndian<u32>* {
    if ((address & 3) != 0)
      return nullptr;
    const u32 host = jit->HostAddress(address);
    if (host == 0 || jit->HostAddress(address + size - 4) != host + size - 4)
      return nullptr;
    return reinterpret_cast<PowerPC::BigEndian<u32>*>(uintptr_t{host});
  };
  const u32 body_address = state.gpr[3];
  const u32 point_address = state.gpr[4];
  const u32 impulse_address = state.gpr[5];
  const u32 sp = state.gpr[1];
  auto* const body_memory = host_range(body_address, Body::SIZE);
  auto* const point_memory = host_range(point_address, 12);
  auto* const impulse_memory = host_range(impulse_address, 12);
  if (!body_memory || !point_memory || !impulse_memory)
    return 0;
  // Nothing that's read may be on the stack that the functions would use, and the vectors may not
  // be part of what changes.
  const auto overlaps = [](u32 a, u32 a_size, u32 b, u32 b_size) {
    return a < b + b_size && b < a + a_size;
  };
  const u32 stack = sp - STACK_SIZE;
  if (overlaps(body_address, Body::SIZE, stack, STACK_SIZE + 8))
    return 0;
  for (const u32 vector : {point_address, impulse_address})
  {
    if (overlaps(vector, 12, stack, STACK_SIZE + 8) ||
        overlaps(vector, 12, body_address + 64, 24) ||
        overlaps(vector, 12, body_address + 164, 68))
    {
      return 0;
    }
  }

  // What the instruction at an address in the function loads from small data.
  bool ok = true;
  const auto read_constant = [&](u32 index) -> float {
    const u32 code = jit->HostAddress(function + index * sizeof(u32));
    if (code == 0)
    {
      ok = false;
      return 0;
    }
    const u32 offset = static_cast<u32>(
        s32{static_cast<s16>(*reinterpret_cast<const PowerPC::BigEndian<u32>*>(uintptr_t{code}))});
    auto* const value = host_range(state.gpr[2] + offset, 4);
    if (!value)
    {
      ok = false;
      return 0;
    }
    return std::bit_cast<float>(static_cast<u32>(*value));
  };
  const float one = read_constant(IMPULSE_ONE_INDEX);
  const float zero = read_constant(IMPULSE_ZERO_INDEX);
  const float scale = read_constant(IMPULSE_SCALE_INDEX);
  const float too_short = read_constant(IMPULSE_SHORT_INDEX);
  const float no_slide = read_constant(IMPULSE_SLIDE_INDEX);
  const double given = std::bit_cast<double>(state.ps[1].PS0AsU64());
  const float given_single = static_cast<float>(given);
  if (!ok || std::bit_cast<u64>(static_cast<double>(given_single)) != std::bit_cast<u64>(given))
    return 0;

  Body body{body_memory, {}};
  for (u32 i = 0; i < Body::SIZE / 4; ++i)
    body.values[i] = std::bit_cast<float>(static_cast<u32>(body_memory[i]));
  Vector point, impulse;
  for (u32 i = 0; i < 3; ++i)
  {
    point[i] = std::bit_cast<float>(static_cast<u32>(point_memory[i]));
    impulse[i] = std::bit_cast<float>(static_cast<u32>(impulse_memory[i]));
  }

  const float inverse_mass = one / body.At(244);
  const float friction = given_single >= zero ? given_single : body.At(240);
  const float squared = impulse[2] * impulse[2] + (impulse[0] * impulse[0] + impulse[1] * impulse[1]);
  if (!(squared == 0 || IsUsual(squared)))
    return 0;
  const Root length = GameSquareRoot(squared);
  u32 cycles = C::ENTRY + length.cycles + C::TOO_SHORT + C::END;

  if (!(length.value <= too_short))
  {
    const float inverse_length = one / length.value;
    Vector arm, direction;
    for (u32 i = 0; i < 3; ++i)
    {
      arm[i] = point[i] - body.At(4 + 4 * i);
      direction[i] = impulse[i] * inverse_length;
    }
    const float arm_squared = arm[2] * arm[2] + (arm[0] * arm[0] + arm[1] * arm[1]);
    const float along = arm[2] * direction[2] + (arm[0] * direction[0] + arm[1] * direction[1]);
    const float across_squared = -(along * along - arm_squared);
    cycles += C::SPLIT;
    float across = zero;
    if (across_squared < no_slide)
    {
      cycles += C::NO_SLIDE;
    }
    else
    {
      if (!(across_squared == 0 || IsUsual(across_squared)))
        return 0;
      const Root root = GameSquareRoot(across_squared);
      across = root.value;
      cycles += C::SLIDE + root.cycles;
    }
    cycles += C::COMPARE;

    if (zero == across)
    {
      cycles += C::ALONG;
      if (state.gpr[6] != 0)
        cycles += C::ALONG_LIMIT + body.Limit(impulse);
    }
    else
    {
      float factor = -(across * inverse_mass - one);
      cycles += C::FACTOR;
      if (factor > zero)
      {
        cycles += C::FACTOR_POSITIVE;
        if (factor > one)
        {
          factor = one;
          cycles += C::FACTOR_ABOVE_ONE;
        }
        cycles += C::SCALE;
        if (state.gpr[6] != 0)
        {
          cycles += C::SCALE_LIMIT +
                    body.Limit({impulse[0] * factor, impulse[1] * factor, impulse[2] * factor});
        }
      }
      cycles += C::TURNS;
      if (state.gpr[7] != 0)
      {
        if (!(arm_squared == 0 || IsUsual(arm_squared)))
          return 0;
        const Root arm_length = GameSquareRoot(arm_squared);
        cycles += C::TURN + arm_length.cycles;
        const float inverse_arm = one / arm_length.value;
        const float amount = inverse_mass * friction;
        Vector u;
        for (u32 i = 0; i < 3; ++i)
          u[i] = arm[i] * inverse_arm;
        const float sliding = u[2] * impulse[2] + (u[0] * impulse[0] + u[1] * impulse[1]);
        Vector d;
        for (u32 i = 0; i < 3; ++i)
          d[i] = ((impulse[i] - u[i] * sliding) * amount) * scale;
        if (!Turn(&body, u, d, zero, one, &cycles))
          return 0;
      }
    }
  }

  // The words that the functions can write.
  const auto for_written = [](const auto& f) {
    for (u32 i = 64 / 4; i < 88 / 4; ++i)
      f(i);
    for (u32 i = 164 / 4; i < 232 / 4; ++i)
      f(i);
  };
  bool has_nan = false;
  for_written([&](u32 i) { has_nan |= body.values[i] != body.values[i]; });
  // (The game and C++ may make different NaNs.)
  if (has_nan)
    return 0;
  for_written([&](u32 i) { body_memory[i] = std::bit_cast<u32>(body.values[i]); });
  // (Events may be late then, see above.)
  state.downcount -= cycles;
  ++jit->m_num_native_impulses;
  return 1;
}
