/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/base/arena.h"

#include <algorithm>
#include <cstring>

#include "xenia/base/assert.h"
#include "xenia/base/math.h"

namespace xe {

Arena::Arena(size_t initial_chunk_size, size_t max_chunk_size,
             size_t max_retained_size)
    : initial_chunk_size_(initial_chunk_size),
      max_chunk_size_(std::max(initial_chunk_size, max_chunk_size)),
      max_retained_size_(std::max(max_chunk_size_, max_retained_size)),
      head_chunk_(nullptr),
      active_chunk_(nullptr) {}

Arena::~Arena() {
  Reset();
  Chunk* chunk = head_chunk_;
  while (chunk) {
    Chunk* next = chunk->next;
    delete chunk;
    chunk = next;
  }
  head_chunk_ = nullptr;
}

void Arena::Reset() {
  // Free oversized chunks and any past the first max_retained_size.
  Chunk** link = &head_chunk_;
  size_t retained_size = 0;

  while (*link) {
    Chunk* chunk = *link;

    if (chunk->capacity > max_chunk_size_ ||
        retained_size + chunk->capacity > max_retained_size_) {
      *link = chunk->next;
      delete chunk;
    } else {
      retained_size += chunk->capacity;
      link = &chunk->next;
    }
  }

  active_chunk_ = head_chunk_;
  if (active_chunk_) {
    active_chunk_->offset = 0;
  }
}

void Arena::DebugFill() {
  auto chunk = head_chunk_;
  while (chunk) {
    std::memset(chunk->buffer, 0xCD, chunk->capacity);
    chunk = chunk->next;
  }
}

void* Arena::Alloc(size_t size, size_t align) {
  assert_true(
      align > 0 && xe::is_pow2(align) && align <= 16,
      "align needs to be a power of 2 and not greater than Chunk alignment");

  // for alignment
  const auto get_padding = [this, align]() -> size_t {
    const size_t mask = align - 1;
    size_t deviation = active_chunk_->offset & mask;
    return (align - deviation) & mask;
  };

  // Double up to max_chunk_size, or fit a larger allocation. A new chunk starts
  // aligned, so it needs no padding.
  const size_t grown_chunk_size =
      active_chunk_ ? std::min(max_chunk_size_, active_chunk_->capacity * 2)
                    : initial_chunk_size_;
  const size_t new_chunk_size = std::max(grown_chunk_size, size + 4_KiB);

  if (active_chunk_) {
    if (active_chunk_->capacity - active_chunk_->offset <
        size + get_padding() + 4_KiB) {
      Chunk* next = active_chunk_->next;

      // A chunk kept from before a Reset may be too small.
      if (!next || next->capacity < size + 4_KiB) {
        auto chunk = new Chunk(new_chunk_size);
        chunk->next = next;
        active_chunk_->next = chunk;
        next = chunk;
      }

      next->offset = 0;
      active_chunk_ = next;
    }
  } else {
    head_chunk_ = active_chunk_ = new Chunk(new_chunk_size);
  }

  active_chunk_->offset += get_padding();
  uint8_t* p = active_chunk_->buffer + active_chunk_->offset;
  active_chunk_->offset += size;
  assert_true((reinterpret_cast<size_t>(p) & (align - 1)) == 0,
              "alignment failed");
  return p;
}

void Arena::Rewind(size_t size) { active_chunk_->offset -= size; }

size_t Arena::CalculateSize() {
  size_t total_length = 0;
  Chunk* chunk = head_chunk_;
  while (chunk) {
    total_length += chunk->offset;
    if (chunk == active_chunk_) {
      break;
    }
    chunk = chunk->next;
  }
  return total_length;
}

void* Arena::CloneContents() {
  size_t total_length = CalculateSize();
  auto result = reinterpret_cast<uint8_t*>(malloc(total_length));
  auto p = result;
  Chunk* chunk = head_chunk_;
  while (chunk) {
    std::memcpy(p, chunk->buffer, chunk->offset);
    p += chunk->offset;
    if (chunk == active_chunk_) {
      break;
    }
    chunk = chunk->next;
  }
  return result;
}

void Arena::CloneContents(void* buffer, size_t buffer_length) {
  uint8_t* p = reinterpret_cast<uint8_t*>(buffer);
  Chunk* chunk = head_chunk_;
  while (chunk) {
    std::memcpy(p, chunk->buffer, chunk->offset);
    p += chunk->offset;
    if (chunk == active_chunk_) {
      break;
    }
    chunk = chunk->next;
  }
}

Arena::Chunk::Chunk(size_t chunk_size)
    : next(nullptr), capacity(chunk_size), buffer(nullptr), offset(0) {
  buffer = reinterpret_cast<uint8_t*>(malloc(capacity));
  assert_true((reinterpret_cast<size_t>(buffer) & size_t(15)) == 0,
              "16 byte alignment required");
}

Arena::Chunk::~Chunk() {
  if (buffer) {
    free(buffer);
  }
}

}  // namespace xe
