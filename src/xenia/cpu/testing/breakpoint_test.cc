/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/cpu/testing/util.h"

// The debugger needs a stack walker, which only exists on Windows.
#if XE_PLATFORM_WIN32 && XE_ARCH_AMD64

#include "xenia/base/exception_handler.h"
#include "xenia/base/mutex.h"
#include "xenia/base/threading.h"
#include "xenia/cpu/breakpoint.h"
#include "xenia/cpu/debug_listener.h"
#include "xenia/cpu/raw_module.h"
#include "xenia/cpu/thread.h"

using namespace xe;
using namespace xe::cpu;

namespace {

constexpr uint32_t kThreadId = 0x100;
constexpr uint32_t kIterations = 3;
constexpr uint32_t kDataAddress = 0x10000000;
constexpr uint32_t kLoopAddress = 0x82000000;
constexpr uint32_t kCode[] = {
    0x38630001,  // loop: addi r3, r3, 1
    0x90650000,  //       stw r3, 0(r5)
    0x7C032000,  //       cmpw r3, r4
    0x4180FFF4,  //       blt loop
    0x4E800020,  //       blr
};

class NullDebugListener : public DebugListener {
  void OnFocus() override {}
  void OnDetached() override {}
  void OnExecutionPaused() override {}
  void OnExecutionContinued() override {}
  void OnExecutionEnded() override {}
  void OnStepCompleted(ThreadDebugInfo*) override {}
  void OnBreakpointHit(Breakpoint*, ThreadDebugInfo*) override {}
};

class DebuggedProcessor {
 public:
  DebuggedProcessor() {
    cvars::debug = true;
    memory.Initialize();
    processor.Setup(std::make_unique<backend::x64::X64Backend>());
    ExceptionHandler::Install(OnException, &processor);
    processor.set_debug_listener(&listener_);

    Alloc(kLoopAddress);
    xe::copy_and_swap(memory.TranslateVirtual<uint32_t*>(kLoopAddress), kCode,
                      xe::countof(kCode));
    auto module = std::make_unique<RawModule>(&processor);
    module->SetAddressRange(kLoopAddress, sizeof(kCode));
    processor.AddModule(std::move(module));
    processor.PreLaunch();
  }
  ~DebuggedProcessor() {
    ExceptionHandler::Uninstall(OnException, &processor);
    cvars::debug = false;
  }

  void Alloc(uint32_t address) {
    REQUIRE(memory.LookupHeap(address)->AllocFixed(
        address, 0x1000, 0, kMemoryAllocationReserve | kMemoryAllocationCommit,
        kMemoryProtectRead | kMemoryProtectWrite));
  }

  Memory memory;
  Processor processor{&memory, nullptr};

 private:
  // Same as Emulator::ExceptionCallback with the debugger attached.
  static bool OnException(Exception* ex, void* data) {
    return static_cast<Processor*>(data)->OnUnhandledException(ex);
  }

  NullDebugListener listener_;
};

// Runs kCode.
class GuestThread : public cpu::Thread {
 public:
  explicit GuestThread(Processor& processor)
      : processor_(processor), state_(&processor, kThreadId, 0) {
    thread_state_ = &state_;
    state_.context()->r[4] = kIterations;
    state_.context()->r[5] = kDataAddress;
    threading::Thread::CreationParameters params;
    params.create_suspended = true;
    thread_ = threading::Thread::Create(params, [this] {
      current_thread_ = this;
      processor_.Execute(&state_, kLoopAddress);
    });
    processor_.OnThreadCreated(0, &state_, this);
    thread_->Resume();
  }
  ~GuestThread() { processor_.OnThreadDestroyed(kThreadId); }

  // Returns true once the thread is stopped in the debugger, or false if it
  // finished instead.
  bool WaitForStop() {
    for (int i = 0; i < 1000; ++i) {
      uint32_t suspend_count;
      thread_->Suspend(&suspend_count);
      thread_->Resume();
      if (suspend_count) {
        return true;
      }
      if (threading::Wait(thread_.get(), false, std::chrono::milliseconds(1)) ==
          threading::WaitResult::kSuccess) {
        return false;
      }
    }
    FAIL("The guest thread neither stopped nor finished");
    return false;
  }

 private:
  Processor& processor_;
  ThreadState state_;
};

}  // namespace

TEST_CASE("BREAKPOINT_CONTINUE", "[debugger]") {
  DebuggedProcessor test;
  test.Alloc(kDataAddress);
  auto function =
      static_cast<GuestFunction*>(test.processor.ResolveFunction(kLoopAddress));

  // What a breakpoint overwrites differs for every instruction, so try all.
  for (uint32_t i = 0; i < xe::countof(kCode); ++i) {
    for (bool host : {false, true}) {
      CAPTURE(i, host);
      const uint32_t address = kLoopAddress + i * 4;
      uint32_t hits = 0;
      Breakpoint breakpoint(
          &test.processor,
          host ? Breakpoint::AddressType::kHost
               : Breakpoint::AddressType::kGuest,
          host ? function->MapGuestAddressToMachineCode(address) : address,
          [&hits](Breakpoint*, ThreadDebugInfo*, uint64_t) { ++hits; });
      test.processor.AddBreakpoint(&breakpoint);

      GuestThread thread(test.processor);
      while (thread.WaitForStop()) {
        REQUIRE(hits <= kIterations);
        test.processor.Continue();
      }
      test.processor.RemoveBreakpoint(&breakpoint);

      const bool in_loop = i != xe::countof(kCode) - 1;
      REQUIRE(hits == (in_loop ? kIterations : 1));
      REQUIRE(thread.thread_state()->context()->r[3] == kIterations);
    }
  }
}

TEST_CASE("BREAKPOINT_STEP", "[debugger]") {
  DebuggedProcessor test;
  test.Alloc(kDataAddress);
  uint32_t hits = 0;
  Breakpoint breakpoint(
      &test.processor, Breakpoint::AddressType::kGuest, kLoopAddress,
      [&hits](Breakpoint*, ThreadDebugInfo*, uint64_t) { ++hits; });
  test.processor.AddBreakpoint(&breakpoint);

  GuestThread thread(test.processor);
  REQUIRE(thread.WaitForStop());
  // Once around the loop, back onto the breakpoint.
  for (uint32_t offset : {0x4, 0x8, 0xC, 0x0}) {
    test.processor.StepGuestInstruction(kThreadId);
    REQUIRE(thread.WaitForStop());
    auto thread_info = test.processor.QueryThreadDebugInfo(kThreadId);
    REQUIRE(thread_info->frames[0].guest_pc == kLoopAddress + offset);
  }
  REQUIRE(hits == 1);

  // Hit again on the last iteration only.
  test.processor.Continue();
  REQUIRE(thread.WaitForStop());
  REQUIRE(hits == 2);
  test.processor.Continue();
  REQUIRE_FALSE(thread.WaitForStop());
  REQUIRE(hits == 2);
  REQUIRE(thread.thread_state()->context()->r[3] == kIterations);
  test.processor.RemoveBreakpoint(&breakpoint);
}

TEST_CASE("UNHANDLED_EXCEPTION_CONTINUE", "[debugger]") {
  DebuggedProcessor test;
  // Nothing is allocated at kDataAddress yet, so the store faults.
  GuestThread thread(test.processor);
  REQUIRE(thread.WaitForStop());
  REQUIRE(test.processor.execution_state() == ExecutionState::kPaused);
  // Continue would hang if the stopped thread still had the global lock.
  REQUIRE(static_cast<bool>(global_critical_region::TryAcquire()));

  test.Alloc(kDataAddress);
  test.processor.Continue();
  REQUIRE_FALSE(thread.WaitForStop());
  REQUIRE(thread.thread_state()->context()->r[3] == kIterations);
}

#endif  // XE_PLATFORM_WIN32 && XE_ARCH_AMD64
