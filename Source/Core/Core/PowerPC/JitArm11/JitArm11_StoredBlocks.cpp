// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// Blocks that had to make room for others in the code region.
//
// Some games need more code than there's room for. Each block that makes room for a new one is then
// soon needed again, and compiling is slow. So these blocks go to ordinary memory, from where they
// come back with a copy: that takes a small part of the time. There they're kept blocks, so it's
// CanRevive() that finds out whether they're still right.
//
// The code may come back to another place. It doesn't depend on that, apart from
//   - branches to something outside of the block: other blocks, the routines, and C++,
//   - the address of the entry in the table of access exits,
//   - and what JitBlock says about where things are.
// There's also data in the code, which must not be mistaken for branches. All of it follows
// something that can be recognized (see MoveCode).

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <new>
#include <optional>
#include <span>
#include <vector>

#include "Common/Align.h"
#include "Common/Assert.h"
#include "Common/CTR/CTRMemory.h"
#include "Common/CommonTypes.h"
#include "Common/Logging/Log.h"
#include "Core/PowerPC/JitArm11/JitArm11.h"

namespace
{
// This much has to stay free, which is a bit more than what KeepBlock() needs. For each byte of
// code in the store, there's about half a byte in JitBlocks and maps.
constexpr size_t MIN_FREE_MEMORY = 9 * 1024 * 1024;
constexpr size_t MIN_STORE_SIZE = 512 * 1024;

constexpr u32 LOAD_NEXT_BUT_ONE = 0xE59F0000;  // ldr r0, [pc, #0]

bool IsBranch(u32 word)
{
  return (word & 0x0E000000) == 0x0A000000 && (word >> 28) != 0xF;
}
}  // namespace

// --- The store ---

// Once the code region is full for the first time.
void JitArm11::CreateStore()
{
  m_wants_store = false;
  const size_t free_memory = GetMemoryForBlocks();
  if (free_memory <= MIN_FREE_MEMORY)
    return;
  const size_t size =
      Common::AlignDown(std::min((free_memory - MIN_FREE_MEMORY) / 3 * 2, m_max_store_size), 4096);
  if (size < MIN_STORE_SIZE)
    return;
  m_store.memory.reset(new (std::nothrow) u8[size]);
  if (!m_store.memory)
    return;
  m_store.size = size;
  NOTICE_LOG_FMT(DYNA_REC, "JitArm11: {} KiB of memory for code that has made room for other code",
                 size / 1024);
}

// Forgets the blocks, too, unless the block cache already has.
void JitArm11::FreeStore(bool erase_blocks)
{
  if (erase_blocks)
  {
    for (const StoredCode& code : m_store.codes)
    {
      if (code.block)
        m_block_cache.EraseKeptBlock(*code.block);
    }
  }
  m_store = {};
}

size_t JitArm11::FreeStoredBlocks()
{
  const size_t size = m_store.size;
  if (size == 0)
    return 0;
  FreeStore(true);
  // As soon as there's enough memory again.
  m_wants_store = true;
  return size;
}

// Takes a block out of the code region, whether it's in use or not. Returns false if it's gone.
bool JitArm11::StoreBlock(JitBlock* block)
{
  if (m_wants_store)
    CreateStore();
  const u8* const code = block->near_begin + sizeof(BlockHeader);
  const u32 size = static_cast<u32>(block->near_end - code);
  if (!m_store.memory || !block->can_be_kept || size > m_store.size / 4)
    return false;

  // The oldest ones make room. The codes follow each other, and there's never one that goes over
  // the end.
  auto& codes = m_store.codes;
  const auto drop_oldest = [this, &codes] {
    if (codes.front().block)
      m_block_cache.EraseKeptBlock(*codes.front().block);
    codes.pop_front();
    ++m_store.first_number;
  };
  if (m_store.next + size > m_store.size)
  {
    while (!codes.empty() && codes.front().offset >= m_store.next)
      drop_oldest();
    m_store.next = 0;
  }
  while (!codes.empty() && codes.front().offset >= m_store.next &&
         codes.front().offset < m_store.next + size)
  {
    drop_oldest();
  }

  u8* const stored = m_store.memory.get() + m_store.next;
  std::memcpy(stored, code, size);
  if (block->is_redirected)
  {
    // Undoes what DestroyBlockEntry() has done, but only here.
    block->is_redirected = false;
    const u32* words = block->entry_code.data();
    for (const u8* const entry : GetRedirectedCode(*block))
    {
      std::memcpy(stored + (entry - code), words, REDIRECT_WORDS * sizeof(u32));
      words += REDIRECT_WORDS;
    }
  }
  block->store_number = m_store.first_number + static_cast<u32>(codes.size());
  codes.push_back({block, m_store.next, size});
  m_store.next += size;
  block->is_stored = true;
  if (!block->is_kept)
    m_block_cache.SetAside(*block);
  m_runs[GetRunsIndex(block->effectiveAddress)].has_kept_block = true;
  return true;
}

// --- Back into the code region ---

// Changes the code of a block, which was at old_begin, for its new place. Returns false if a branch
// can't reach its target from there.
bool JitArm11::MoveCode(std::span<u32> code, const u8* old_begin, const u8* new_begin,
                        size_t table_index) const
{
  static_assert(sizeof(FormatCheck) == 4 * sizeof(u32));
  const auto begin = static_cast<s32>(reinterpret_cast<uintptr_t>(old_begin));
  const s32 end = begin + static_cast<s32>(code.size_bytes());
  const s32 distance = static_cast<s32>(reinterpret_cast<uintptr_t>(new_begin)) - begin;
  const auto is_target = [](s32 target, const u8* routine) {
    return target == static_cast<s32>(reinterpret_cast<uintptr_t>(routine));
  };

  size_t literal = code.size();
  for (size_t i = 0; i < table_index; ++i)
  {
    if (i == literal)
      continue;
    u32& word = code[i];
    if (word == LOAD_NEXT_BUT_ONE)
      literal = i + 2;
    if (!IsBranch(word))
      continue;
    const s32 offset = static_cast<s32>(word << 8) >> 6;
    const s32 target = begin + static_cast<s32>(i * sizeof(u32)) + 8 + offset;
    if (target >= begin && target < end)
      continue;
    const s32 new_offset = offset - distance;
    constexpr s32 LIMIT = 1 << 25;
    if (new_offset < -LIMIT || new_offset >= LIMIT)
      return false;
    word = (word & 0xFF000000) | ((static_cast<u32>(new_offset) >> 2) & 0x00FFFFFF);
    // The data for these two comes right after the call.
    if (is_target(target, m_repair_formats))
      i += 4;
    else if (is_target(target, m_speculation_failed))
      i += SpeculationExit::GetSize(code[i + 1]);
  }
  return true;
}

// Puts the code of a stored block at the end of its ring. Returns false if that's not possible, and
// the block is gone then.
bool JitArm11::PlaceStoredBlock(JitBlock* block)
{
  StoredCode& stored = m_store.codes[block->store_number - m_store.first_number];
  ASSERT(stored.block == block);
  std::vector<u32> code(stored.size / sizeof(u32));
  std::memcpy(code.data(), m_store.memory.get() + stored.offset, stored.size);
  // What makes room now may take its place in the store.
  stored.block = nullptr;
  block->is_stored = false;

  u8* const old_begin = block->near_begin;
  const u8* const old_code = old_begin + sizeof(BlockHeader);
  const std::optional<size_t> table = FindAccessExitTable(code, block->checked_entry);
  CodeRing* const ring = block->is_hot ? &m_hot_code : &m_usual_code;
  const size_t size = Common::AlignUp(sizeof(BlockHeader) + code.size() * sizeof(u32),
                                      sizeof(BlockHeader));
  if (!table || !MakeRoom(ring, size + CACHE_LINE_SIZE))
  {
    m_block_cache.EraseKeptBlock(*block);
    return false;
  }

  // The entry is at the start of a cache line, if possible (see ReserveEntry). It stays that way.
  static_assert(sizeof(void*) != 4 || CACHE_LINE_SIZE % sizeof(BlockHeader) == 0);
  u8* begin = ring->next_block;
  const size_t padding =
      (reinterpret_cast<uintptr_t>(old_begin) - reinterpret_cast<uintptr_t>(begin)) %
      CACHE_LINE_SIZE;
  if (!MoveCode(code, old_code, begin + padding + sizeof(BlockHeader), *table))
  {
    m_block_cache.EraseKeptBlock(*block);
    return false;
  }
  if (padding != 0)
  {
    *GetHeader(begin) = {.block = nullptr, .next = begin + padding};
    begin += padding;
  }
  ring->next_block = begin + size;
  *GetHeader(begin) = {.block = block, .next = ring->next_block};

  const std::ptrdiff_t distance = begin - old_begin;
  block->near_begin += distance;
  block->near_end += distance;
  block->far_begin += distance;
  block->normalEntry += distance;
  block->checked_entry += distance;
  for (JitBlock::LinkData& link : block->linkData)
    link.exitPtrs += distance;
  code[*table + 1] = static_cast<u32>(reinterpret_cast<uintptr_t>(block->checked_entry));
  std::memcpy(begin + sizeof(BlockHeader), code.data(), code.size() * sizeof(u32));
  ++m_restored_blocks;
  return true;
}
