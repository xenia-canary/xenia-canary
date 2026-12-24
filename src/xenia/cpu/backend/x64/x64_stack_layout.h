/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2015 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_CPU_BACKEND_X64_X64_STACK_LAYOUT_H_
#define XENIA_CPU_BACKEND_X64_X64_STACK_LAYOUT_H_

#include "xenia/base/vec128.h"
#include "xenia/cpu/backend/x64/x64_backend.h"
#include "xenia/cpu/backend/x64/x64_emitter.h"

namespace xe {
namespace cpu {
namespace backend {
namespace x64 {

class StackLayout {
 public:
  /**
   * Stack Layout
   * ----------------------------
   * NOTE: stack must always be 16b aligned.
   *
   * Thunk stack:
   *      Non-Volatile         Volatile
   *  +------------------+------------------+
   *  | arg temp, 3 * 8  | arg temp, 3 * 8  | rsp + 0x000
   *  |                  |                  |
   *  |                  |                  |
   *  +------------------+------------------+
   *  | rbx              | (unused)         | rsp + 0x018
   *  +------------------+------------------+
   *  | rbp              | rcx              | rsp + 0x020
   *  +------------------+------------------+
   *  | rcx (Win32)      | rdx              | rsp + 0x028
   *  +------------------+------------------+
   *  | rsi (Win32)      | rsi (SysV)       | rsp + 0x030
   *  +------------------+------------------+
   *  | rdi (Win32)      | rdi (SysV)       | rsp + 0x038
   *  +------------------+------------------+
   *  | r12              | r8               | rsp + 0x040
   *  +------------------+------------------+
   *  | r13              | r9               | rsp + 0x048
   *  +------------------+------------------+
   *  | r14              | r10              | rsp + 0x050
   *  +------------------+------------------+
   *  | r15              | r11              | rsp + 0x058
   *  +------------------+------------------+
   *  | xmm6 (Win32)     | (unused)         | rsp + 0x060
   *  |                  |                  |
   *  +------------------+------------------+
   *  | xmm7 (Win32)     | xmm1             | rsp + 0x070
   *  |                  |                  |
   *  +------------------+------------------+
   *  | xmm8 (Win32)     | xmm2             | rsp + 0x080
   *  |                  |                  |
   *  +------------------+------------------+
   *  | xmm9 (Win32)     | xmm3             | rsp + 0x090
   *  |                  |                  |
   *  +------------------+------------------+
   *  | xmm10 (Win32)    | xmm4             | rsp + 0x0A0
   *  |                  |                  |
   *  +------------------+------------------+
   *  | xmm11 (Win32)    | xmm5             | rsp + 0x0B0
   *  |                  |                  |
   *  +------------------+------------------+
   *  | xmm12 (Win32)    | xmm6 (SysV)      | rsp + 0x0C0
   *  |                  |                  |
   *  +------------------+------------------+
   *  | xmm13 (Win32)    | xmm7 (SysV)      | rsp + 0x0D0
   *  |                  |                  |
   *  +------------------+------------------+
   *  | xmm14 (Win32)    | xmm8 (SysV)      | rsp + 0x0E0
   *  |                  |                  |
   *  +------------------+------------------+
   *  | xmm15 (Win32)    | xmm9 (SysV)      | rsp + 0x0F0
   *  |                  |                  |
   *  +------------------+------------------+
   *  | (not in Win32)   | xmm10 (SysV)     | rsp + 0x100
   *  |                  |                  |
   *  +------------------+------------------+
   *  | (not in Win32)   | xmm11 (SysV)     | rsp + 0x110
   *  |                  |                  |
   *  +------------------+------------------+
   *  | (not in Win32)   | xmm12 (SysV)     | rsp + 0x120
   *  |                  |                  |
   *  +------------------+------------------+
   *  | (not in Win32)   | xmm13 (SysV)     | rsp + 0x130
   *  |                  |                  |
   *  +------------------+------------------+
   *  | (not in Win32)   | xmm14 (SysV)     | rsp + 0x140
   *  |                  |                  |
   *  +------------------+------------------+
   *  | (not in Win32)   | xmm15 (SysV)     | rsp + 0x150
   *  |                  |                  |
   *  +------------------+------------------+
   *  | (padding)        | (padding)        | Win32: rsp + 0x100, SysV: 0x160
   *  +------------------+------------------+
   *  | (return address) | (return address) | Win32: rsp + 0x108, SysV: 0x168
   *  +------------------+------------------+
   *  | (rcx home)       | (unused)         | Win32: rsp + 0x110
   *  +------------------+------------------+
   *  | (rdx home)       | (unused)         | Win32: rsp + 0x118
   *  +------------------+------------------+
   */
#if XE_PLATFORM_WIN32
  // Nonvolatile xmm6-xmm15, or volatile xmm0-xmm5.
  static constexpr size_t THUNK_XMM_COUNT = 10;
#else
  // Volatile xmm0-xmm15, there are no nonvolatile ones.
  static constexpr size_t THUNK_XMM_COUNT = 16;
#endif
  XEPACKEDSTRUCT(Thunk, {
    uint64_t arg_temp[3];
    uint64_t r[9];
    vec128_t xmm[THUNK_XMM_COUNT];
  });
  static_assert(sizeof(Thunk) % 16 == 0,
                "sizeof(Thunk) must be a multiple of 16!");
  static constexpr size_t THUNK_STACK_SIZE = sizeof(Thunk) + 8;

  /**
   *
   *
   * Guest stack:
   *  +------------------+
   *  | arg temp, 3 * 8  | rsp + 0
   *  |                  |
   *  |                  |
   *  +------------------+
   *  | scratch, 48b     | rsp + 32
   *  |                  |
   *  +------------------+
   *  | rcx / context    | rsp + 80
   *  +------------------+
   *  | guest ret addr   | rsp + 88
   *  +------------------+
   *  | call ret addr    | rsp + 96
   *  +------------------+
   *    ... locals ...
   *  +------------------+
   *  | (return address) |
   *  +------------------+
   *
   */
  static constexpr size_t GUEST_STACK_SIZE = 104;
  // was GUEST_CTX_HOME, can't remove because that'd throw stack alignment off.
  // instead, can be used as a temporary in sequences
  static constexpr size_t GUEST_SCRATCH = 0;

  // when profiling is on, this stores the nanosecond time at the start of the
  // function
  static constexpr size_t GUEST_PROFILER_START = 80;
  static constexpr size_t GUEST_RET_ADDR = 88;
  static constexpr size_t GUEST_CALL_RET_ADDR = 96;
};

}  // namespace x64
}  // namespace backend
}  // namespace cpu
}  // namespace xe

#endif  // XENIA_CPU_BACKEND_X64_X64_STACK_LAYOUT_H_
