// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// JitArm11: runs a few functions that games spend much time in as C++, with the same results in
// registers, flags and memory, and (nearly) the same number of cycles.
//
// - The square root of the C library (fdlibm's __ieee754_sqrt), which finds its result bit by bit with
//   integers. Wii Sports spends much of its time in it.
// - From the physics of Wii Sports, which more than half of the time goes to in bowling: what makes
//   the axes of a rotation perpendicular again. Of this one, only what functions have to leave as it
//   is comes out the same: neither the registers that they may change nor their old stack frames.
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
