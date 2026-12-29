/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2022 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/gpu/graphics_system.h"

#include <charconv>
#include <cstdlib>

#include "third_party/fmt/include/fmt/format.h"
#include "xenia/base/byte_stream.h"
#include "xenia/base/clock.h"
#include "xenia/base/logging.h"
#include "xenia/base/math.h"
#include "xenia/base/profiling.h"
#include "xenia/base/threading.h"
#include "xenia/base/utf8.h"
#include "xenia/config.h"
#include "xenia/emulator.h"
#include "xenia/gpu/command_processor.h"
#include "xenia/gpu/gpu_flags.h"
#include "xenia/kernel/kernel_state.h"
#include "xenia/ui/graphics_provider.h"
#include "xenia/ui/imgui_crash_dialog.h"
#include "xenia/ui/window.h"
#include "xenia/ui/windowed_app_context.h"

DEFINE_uint32(custom_internal_display_resolution_x, 0,
              "Custom width. See internal_display_resolution. Range 1-1920.",
              "Video", cvar::ApplyTime::kNextTitle);
DEFINE_uint32(custom_internal_display_resolution_y, 0,
              "Custom height. See internal_display_resolution. Range 1-1080.\n",
              "Video", cvar::ApplyTime::kNextTitle);

DEFINE_bool(
    store_shaders, true,
    "Store shaders persistently and load them when loading games to avoid "
    "runtime spikes and freezes when playing the game not for the first time.",
    "GPU.Debug", cvar::ApplyTime::kNextTitle);

namespace xe {
namespace gpu {

// Nvidia Optimus/AMD PowerXpress support.
// These exports force the process to trigger the discrete GPU in multi-GPU
// systems.
// https://developer.download.nvidia.com/devzone/devcenter/gamegraphics/files/OptimusRenderingPolicies.pdf
// https://stackoverflow.com/questions/17458803/amd-equivalent-to-nvoptimusenablement
#if XE_PLATFORM_WIN32
extern "C" {
__declspec(dllexport) uint32_t NvOptimusEnablement = 0x00000001;
__declspec(dllexport) uint32_t AmdPowerXpressRequestHighPerformance = 1;
}  // extern "C"
#endif  // XE_PLATFORM_WIN32

GraphicsSystem::GraphicsSystem() : frame_limiter_worker_running_(false) {
  register_file_ = reinterpret_cast<RegisterFile*>(memory::AllocFixed(
      nullptr, sizeof(RegisterFile), memory::AllocationType::kReserveCommit,
      memory::PageAccess::kReadWrite));
}

GraphicsSystem::~GraphicsSystem() = default;

// The trace writer is compiled out of Release unless XENIA_ENABLE_GPU_TRACE is
// enabled.
constexpr bool kTraceCaptureAvailable =
    XE_ENABLE_TRACE_WRITER_INSTRUMENTATION != 0;

static void WarnTraceCaptureUnavailable() {
  XELOGW(
      "GPU trace capture isn't built into this configuration; use a Debug "
      "build or enable the XENIA_ENABLE_GPU_TRACE CMake option");
}

X_STATUS GraphicsSystem::Setup(cpu::Processor* processor,
                               kernel::KernelState* kernel_state,
                               ui::WindowedAppContext* app_context,
                               bool with_presentation) {
  memory_ = processor->memory();
  processor_ = processor;
  kernel_state_ = kernel_state;
  app_context_ = app_context;

  scaled_aspect_x_ = 16;
  scaled_aspect_y_ = 9;

  if (with_presentation && provider_) {
    // Safe if either the UI thread call or the presenter creation fails.
    if (app_context_) {
      app_context_->CallInUIThreadSynchronous([this]() {
        presenter_ = provider_->CreatePresenter(
            [this](bool is_responsible, bool statically_from_ui_thread) {
              OnHostGpuLossFromAnyThread(is_responsible,
                                         "Lost while presenting");
            });
      });
    } else {
      // May be needed for offscreen use, such as capturing the guest output
      // image.
      presenter_ = provider_->CreatePresenter(
          [this](bool is_responsible, bool statically_from_ui_thread) {
            OnHostGpuLossFromAnyThread(is_responsible, "Lost while presenting");
          });
    }

    if (presenter_) {
      presenter_->SetFrameRateSource([this]() { return GetFramesPerSecond(); });
    }
  }

  // Create command processor. This will spin up a thread to process all
  // incoming ringbuffer packets.
  command_processor_ = CreateCommandProcessor();

  // Trace requests from the command line, made before Initialize starts the
  // command processor thread, which reads the frame numbers on every swap.
  if (cvars::trace_gpu_stream) {
    BeginTracing();
  }
  std::vector<uint32_t> trace_frame_numbers;
  for (std::string_view frame :
       utf8::split(cvars::trace_gpu_frames, ", ", true)) {
    uint32_t frame_number;
    auto [end, error] = std::from_chars(
        frame.data(), frame.data() + frame.size(), frame_number);
    if (error != std::errc() || end != frame.data() + frame.size()) {
      XELOGW("Ignoring invalid frame number \"{}\" in trace_gpu_frames", frame);
      continue;
    }
    trace_frame_numbers.push_back(frame_number);
  }
  if (!trace_frame_numbers.empty()) {
    if constexpr (kTraceCaptureAvailable) {
      command_processor_->SetTraceFrameNumbers(cvars::trace_gpu_prefix,
                                               std::move(trace_frame_numbers));
    } else {
      WarnTraceCaptureUnavailable();
    }
  }

  if (!command_processor_->Initialize()) {
    XELOGE("Unable to initialize command processor");
    return X_STATUS_UNSUCCESSFUL;
  }

  // Let the processor know we want register access callbacks.
  memory_->AddVirtualMappedRange(
      0x7FC80000, 0xFFFF0000, 0x0000FFFF, this,
      reinterpret_cast<cpu::MMIOReadCallback>(ReadRegisterThunk),
      reinterpret_cast<cpu::MMIOWriteCallback>(WriteRegisterThunk));

  // Frame limiter thread.
  frame_limiter_worker_running_ = true;
  frame_limiter_worker_thread_ =
      kernel::object_ref<kernel::XHostThread>(new kernel::XHostThread(
          kernel_state_, 128 * 1024, 0,
          [this]() {
            uint64_t last_frame_time = Clock::QueryGuestTickCount();
            // Deadline the Linux branch paces to, and the most lateness it
            // will try to make up before giving the missed beats up.
            using steady_time_point = std::chrono::steady_clock::time_point;
            steady_time_point next_vblank_deadline{};
            constexpr auto kMaxVblankCatchUp = std::chrono::seconds(1);
            (void)next_vblank_deadline;
            (void)kMaxVblankCatchUp;
    // Sleep for 90% of the vblank duration on Windows, spin for 10%
    // Linux uses full sleep duration due to scheduler quantum issues
#if XE_PLATFORM_WIN32
            constexpr double duration_scalar = 0.90;
#endif
#if XE_PLATFORM_LINUX
            constexpr double duration_scalar = 1.0;
#endif

            while (frame_limiter_worker_running_) {
              ClearStaleFrameRate();

              // If there is no title running then there is no need for guest
              // frame limiter thread.
              if (!kernel_state_->is_title_open()) {
                xe::threading::Sleep(std::chrono::milliseconds(100));
                continue;
              }

              const bool is_vsync_enabled = cvars::vsync;
              uint64_t normalized_framerate_limit = cvars::framerate_limit;

              // If VSYNC is enabled, but frames are not limited,
              // lock framerate at default value of 60
              if (normalized_framerate_limit == 0 && is_vsync_enabled) {
                normalized_framerate_limit = 60;
              }

              const double vsync_duration_d =
                  std::max(5.0, 1000.0 / double(normalized_framerate_limit));

              register_file()->values[XE_GPU_REG_D1MODE_V_COUNTER] +=
                  GetResolution().second;

#if XE_PLATFORM_WIN32
              if (is_vsync_enabled) {
                const uint64_t current_time = Clock::QueryGuestTickCount();
                const uint64_t tick_freq = Clock::guest_tick_frequency();
                const uint64_t time_delta = current_time - last_frame_time;
                const double elapsed_d =
                    static_cast<double>(time_delta) /
                    (static_cast<double>(tick_freq) / 1000.0);
                if (elapsed_d >= vsync_duration_d) {
                  last_frame_time = current_time;

                  MarkVblank();
                  const uint64_t estimated_nanoseconds = static_cast<uint64_t>(
                      (vsync_duration_d * 1000000.0) *
                      duration_scalar);  // 1000 microseconds = 1 ms

                  threading::NanoSleep(estimated_nanoseconds);
                }
              }

              if (!is_vsync_enabled) {
                MarkVblank();
                if (normalized_framerate_limit > 0) {
                  // framerate_limit is over 0, vsync disabled
                  //  - No VSYNC + limited frames defined by user
                  uint64_t framerate_limited_sleep_time =
                      1000000000 / normalized_framerate_limit;
                  xe::threading::NanoSleep(framerate_limited_sleep_time);
                } else {
                  // framerate_limit is 0, vsync disabled
                  //  - No VSYNC + unlimited frames
                  xe::threading::Sleep(std::chrono::milliseconds(1));
                }
              }
#endif
#if XE_PLATFORM_LINUX
              MarkVblank();

              if (is_vsync_enabled || normalized_framerate_limit > 0) {
                uint64_t sleep_duration_ns =
                    static_cast<uint64_t>(vsync_duration_d * 1000000.0);
                if (!is_vsync_enabled && normalized_framerate_limit > 0) {
                  sleep_duration_ns = 1000000000 / normalized_framerate_limit;
                }
                // Sleeping a flat period from wherever the thread woke makes
                // the real period that period plus the interrupt dispatch
                // plus the scheduler's wake-up latency, and none of it is
                // ever made up. Audio drains at the device's own fixed rate,
                // so a beat the guest does not get is picture time lost
                // against the sound for good. Pace to a deadline instead and
                // deliver the missed beats.
                const auto period = std::chrono::nanoseconds(std::max<int64_t>(
                    1, static_cast<int64_t>(
                           static_cast<double>(sleep_duration_ns) /
                           Clock::guest_time_scalar())));
                auto now = std::chrono::steady_clock::now();
                // A pause is not missed beats: start again from now after
                // one.
                if (vblank_deadline_reset_.exchange(false) ||
                    next_vblank_deadline == steady_time_point()) {
                  next_vblank_deadline = now;
                }
                next_vblank_deadline += period;
                if (next_vblank_deadline > now) {
                  threading::NanoSleep(
                      std::chrono::duration_cast<std::chrono::nanoseconds>(
                          next_vblank_deadline - now)
                          .count());
                } else if (now - next_vblank_deadline > kMaxVblankCatchUp) {
                  // Further behind than catching up could hide: give the
                  // missed beats up rather than running the guest fast
                  // through what was a real freeze.
                  next_vblank_deadline = now + period;
                  threading::NanoSleep(period.count());
                }
                // Otherwise loop straight round without sleeping, delivering
                // the missed beats until the guest has had as many as real
                // time says it should.
              } else {
                // Don't catch up on this time if a limit is set later.
                next_vblank_deadline = steady_time_point();
                xe::threading::Sleep(std::chrono::milliseconds(1));
              }
#endif
            }
            return 0;
          },
          kernel_state->GetIdleProcess()));
  // As we run vblank interrupts the debugger must be able to suspend us.
  frame_limiter_worker_thread_->set_can_debugger_suspend(true);
  frame_limiter_worker_thread_->set_name("GPU Frame limiter");
  frame_limiter_worker_thread_->Create();
  // The Windows branch spins for part of each period, which is what the
  // lowest priority is for. The Linux branch only sleeps, so there it buys
  // nothing and costs wake-up latency: kLowest maps to nice 15 against nice 0
  // for every other thread in the process, and any other busy program then
  // delays the guest's vblanks.
#if XE_PLATFORM_WIN32
  frame_limiter_worker_thread_->thread()->set_priority(
      threading::ThreadPriority::kLowest);
#else
  frame_limiter_worker_thread_->thread()->set_priority(
      threading::ThreadPriority::kNormal);
#endif

  return X_STATUS_SUCCESS;
}

void GraphicsSystem::Shutdown() {
  if (command_processor_) {
    EndTracing();
    command_processor_->Shutdown();
    command_processor_.reset();
  }

  if (frame_limiter_worker_thread_) {
    frame_limiter_worker_running_ = false;
    frame_limiter_worker_thread_->Wait(0, kernel::X_KPROCESSOR_MODE::KernelMode,
                                       0, nullptr);
    frame_limiter_worker_thread_.reset();
  }

  if (presenter_) {
    if (app_context_) {
      app_context_->CallInUIThreadSynchronous([this]() { presenter_.reset(); });
    }
    // If there's no app context (thus the presenter is owned by the thread that
    // initialized the GraphicsSystem) or can't be queueing UI thread calls
    // anymore, shutdown anyway.
    presenter_.reset();
  }

  provider_.reset();
}

void GraphicsSystem::OnHostGpuLossFromAnyThread(bool is_responsible,
                                                std::string_view reason) {
  // TODO(Triang3l): Somehow gain exclusive ownership of the Provider (may be
  // used by the command processor, the presenter, and possibly anything else,
  // it's considered free-threaded, except for lifetime management which will be
  // involved in this case) and reset it so a new host GPU API device is
  // created. Then ask the command processor to reset itself in its thread, and
  // ask the UI thread to reset the Presenter (the UI thread manages its
  // lifetime - but if there's no WindowedAppContext, either don't reset it as
  // in this case there's no user who needs uninterrupted gameplay, or somehow
  // protect it with a mutex so any thread can be considered a UI thread and
  // reset).
  if (host_gpu_loss_reported_.test_and_set(std::memory_order_relaxed)) {
    return;
  }

  config::SaveConfig();

  constexpr std::string_view kMessage =
      "Graphics device lost (probably due to an internal error)";

  XELOGE("{} - backend {}, {}{}", kMessage, name(),
         is_responsible ? "caused by Xenia" : "caused externally",
         reason.empty() ? std::string() : fmt::format(", {}", reason));
  FlushLog();

  // ImGui is drawn on the lost device, so the usual crash dialog can't be
  // shown. Fall back to the plain message box if there's no window.
  Emulator* emulator = kernel_state_ ? kernel_state_->emulator() : nullptr;

  if (emulator) {
    ui::CrashReport report;
    report.heading = "The graphics device was lost";
    report.description =
        "The graphics device stopped responding. This is likely caused by a "
        "GPU driver crash.\n"
        "Copy the details or attach the log when reporting this crash.";

    report.details.emplace_back("Backend", name());

    if (!reason.empty()) {
      report.details.emplace_back("Reason", std::string(reason));
    }

    if (emulator->ShowNativeCrashDialog(std::move(report))) {
      ShutdownLogging();
      std::exit(EXIT_FAILURE);
    }
  }

  xe::FatalError(kMessage);
}

uint32_t GraphicsSystem::ReadRegisterThunk(void* ppc_context,
                                           GraphicsSystem* gs, uint32_t addr) {
  return gs->ReadRegister(addr);
}

void GraphicsSystem::WriteRegisterThunk(void* ppc_context, GraphicsSystem* gs,
                                        uint32_t addr, uint32_t value) {
  gs->WriteRegister(addr, value);
}

uint32_t GraphicsSystem::ReadRegister(uint32_t addr) {
  uint32_t r = (addr & 0xFFFF) / 4;

  switch (r) {
    case 0x0F00:  // RB_EDRAM_TIMING
      return 0x08100748;
    case 0x0F01:  // RB_BC_CONTROL
      return 0x0000200E;
    case 0x0F2D:  // RB_HSIO_INTERFACE_ALIGNER_VALUE
      return 0x00BBBBBB;
    case 0x1951:  // interrupt status
      return 1;   // vblank
    case 0x1961:  // AVIVO_D1MODE_VIEWPORT_SIZE
                  // Screen res - 1280x720
                  // maximum [width(0x0FFF), height(0x0FFF)]
      return 0x050002D0;
    default:
      if (!register_file()->IsValidRegister(r)) {
        XELOGE("GPU: Read from unknown register ({:04X})", r);
      }
  }

  assert_true(r < RegisterFile::kRegisterCount);
  return register_file()->values[r];
}

void GraphicsSystem::WriteRegister(uint32_t addr, uint32_t value) {
  uint32_t r = (addr & 0xFFFF) / 4;

  switch (r) {
    case 0x01C5:  // CP_RB_WPTR
      command_processor_->UpdateWritePointer(value);
      break;
    case 0x0F01:  // RB_BC_CONTROL
      break;
    case 0x0F2D:  // RB_HSIO_INTERFACE_ALIGNER_VALUE
      break;
    case 0x1844:  // AVIVO_D1GRPH_PRIMARY_SURFACE_ADDRESS
      break;
    default:
      XELOGW("Unknown GPU register {:04X} write: {:08X}", r, value);
      break;
  }

  assert_true(r < RegisterFile::kRegisterCount);
  this->register_file()->values[r] = value;
}

void GraphicsSystem::InitializeRingBuffer(uint32_t ptr, uint32_t size_log2) {
  command_processor_->InitializeRingBuffer(ptr, size_log2);
}

void GraphicsSystem::EnableReadPointerWriteBack(uint32_t ptr,
                                                uint32_t block_size_log2) {
  command_processor_->EnableReadPointerWriteBack(ptr, block_size_log2);
}

void GraphicsSystem::SetInterruptCallback(uint32_t callback,
                                          uint32_t user_data) {
  interrupt_callback_ = callback;
  interrupt_callback_data_ = user_data;
  XELOGGPU("SetInterruptCallback({:08X}, {:08X})", callback, user_data);
}

void GraphicsSystem::DispatchInterruptCallback(uint32_t source, uint32_t cpu) {
  // Counted before the callback is read, for DetachTitle.
  interrupt_dispatch_count_.fetch_add(1);
  kernel_state()->EmulateCPInterruptDPC(interrupt_callback_,
                                        interrupt_callback_data_, source, cpu);
  interrupt_dispatch_count_.fetch_sub(1);
}

void GraphicsSystem::DetachTitle() {
  SetInterruptCallback(0, 0);
  // Let a callback already being dispatched finish.
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(2);

  while (interrupt_dispatch_count_.load() != 0) {
    if (std::chrono::steady_clock::now() >= deadline) {
      XELOGW("GraphicsSystem: Interrupt callback is still running");
      break;
    }

    xe::threading::Sleep(std::chrono::milliseconds(1));
  }

  if (command_processor_) {
    command_processor_->DisableReadPointerWriteBack();
  }
}

void GraphicsSystem::ClearGuestOutput() {
  if (!presenter_ || !command_processor_) {
    return;
  }

  // Guest output is refreshed from the command processor thread. A zero size
  // disables it, presenting a black screen until the next title swaps.
  command_processor_->CallInThread(
      [this]() { presenter_->RefreshGuestOutput(0, 0, 0, 0, nullptr); });
}

void GraphicsSystem::MarkVblank() {
  SCOPE_profile_cpu_f("gpu");

  // Increment vblank counter (so the game sees us making progress).
  command_processor_->increment_counter();

  // TODO(benvanik): we shouldn't need to do the dispatch here, but there's
  //     something wrong and the CP will block waiting for code that
  //     needs to be run in the interrupt.
  DispatchInterruptCallback(0, 2);
}

void GraphicsSystem::OnGuestSwap() {
  const uint64_t now = Clock::QueryHostTickCount();

  if (!frame_rate_tick_frequency_) {
    frame_rate_tick_frequency_ =
        std::max<uint64_t>(Clock::QueryHostTickFrequency(), 1);
  }

  frame_rate_last_swap_ticks_.store(now, std::memory_order_relaxed);

  const uint64_t previous_swap_ticks = frame_rate_previous_swap_ticks_;
  frame_rate_previous_swap_ticks_ = now;

  // First swap, or first after a stall: restart the period.
  if (!previous_swap_ticks ||
      now - previous_swap_ticks >=
          frame_rate_tick_frequency_ * kFrameRateStallMs / 1000) {
    frame_rate_period_start_ticks_ = now;
    frame_rate_period_swaps_ = 0;
    return;
  }

  ++frame_rate_period_swaps_;

  const uint64_t elapsed_ticks = now - frame_rate_period_start_ticks_;
  if (elapsed_ticks < frame_rate_tick_frequency_ * kFrameRatePeriodMs / 1000) {
    return;
  }

  PublishFrameRate(float(double(frame_rate_period_swaps_) *
                         double(frame_rate_tick_frequency_) /
                         double(elapsed_ticks)));

  frame_rate_period_start_ticks_ = now;
  frame_rate_period_swaps_ = 0;
}

void GraphicsSystem::SetFrameRateCallback(std::function<void()> callback) {
  std::lock_guard<std::mutex> lock(frame_rate_mutex_);
  frame_rate_callback_ = std::move(callback);
}

void GraphicsSystem::PublishFrameRate(float frames_per_second) {
  std::lock_guard<std::mutex> lock(frame_rate_mutex_);

  frame_rate_frames_per_second_.store(frames_per_second,
                                      std::memory_order_relaxed);

  if (frame_rate_callback_) {
    frame_rate_callback_();
  }
}

void GraphicsSystem::ClearStaleFrameRate() {
  if (frame_rate_frames_per_second_.load(std::memory_order_relaxed) == 0.0f) {
    return;
  }

  if (kernel_state_->is_title_open()) {
    const uint64_t last_swap_ticks =
        frame_rate_last_swap_ticks_.load(std::memory_order_relaxed);
    const uint64_t now = Clock::QueryHostTickCount();
    const uint64_t stall_ticks =
        Clock::QueryHostTickFrequency() * kFrameRateStallMs / 1000;

    if (now < last_swap_ticks || now - last_swap_ticks < stall_ticks) {
      return;
    }
  }

  PublishFrameRate(0.0f);
}

void GraphicsSystem::ClearCaches() {
  command_processor_->CallInThread(
      [&]() { command_processor_->ClearCaches(); });
}

void GraphicsSystem::InitializeShaderStorage(
    const std::filesystem::path& cache_root, uint32_t title_id, bool blocking,
    std::function<void()> completion_callback) {
  if (!cvars::store_shaders) {
    if (completion_callback) {
      completion_callback();
    }
    return;
  }
  if (blocking) {
    if (command_processor_->is_paused()) {
      // Safe to run on any thread while the command processor is paused, no
      // race condition.
      command_processor_->InitializeShaderStorage(
          cache_root, title_id, true, std::move(completion_callback));
    } else {
      xe::threading::Fence fence;
      command_processor_->CallInThread(
          [this, cache_root, title_id, &fence,
           completion_callback = std::move(completion_callback)]() mutable {
            command_processor_->InitializeShaderStorage(
                cache_root, title_id, true, std::move(completion_callback));
            fence.Signal();
          });
      fence.Wait();
    }
  } else {
    command_processor_->CallInThread(
        [this, cache_root, title_id,
         completion_callback = std::move(completion_callback)]() mutable {
          command_processor_->InitializeShaderStorage(
              cache_root, title_id, false, std::move(completion_callback));
        });
  }
}

void GraphicsSystem::RequestFrameTrace() {
  if constexpr (kTraceCaptureAvailable) {
    command_processor_->RequestFrameTrace(cvars::trace_gpu_prefix);
  } else {
    WarnTraceCaptureUnavailable();
  }
}

void GraphicsSystem::BeginTracing() {
  if constexpr (kTraceCaptureAvailable) {
    command_processor_->BeginTracing(cvars::trace_gpu_prefix);
  } else {
    WarnTraceCaptureUnavailable();
  }
}

void GraphicsSystem::EndTracing() { command_processor_->EndTracing(); }

void GraphicsSystem::Pause() {
  paused_ = true;

  command_processor_->Pause();
}

void GraphicsSystem::Resume() {
  paused_ = false;
  vblank_deadline_reset_ = true;

  command_processor_->Resume();
}

bool GraphicsSystem::Save(ByteStream* stream) {
  stream->Write<uint32_t>(interrupt_callback_);
  stream->Write<uint32_t>(interrupt_callback_data_);

  return command_processor_->Save(stream);
}

bool GraphicsSystem::Restore(ByteStream* stream) {
  interrupt_callback_ = stream->Read<uint32_t>();
  interrupt_callback_data_ = stream->Read<uint32_t>();

  return command_processor_->Restore(stream);
}

std::pair<uint32_t, uint32_t> GraphicsSystem::GetResolution() const {
  if (!kernel_state_) {
    return {1280, 720};
  }

  if (cvars::custom_internal_display_resolution_x != 0 &&
      cvars::custom_internal_display_resolution_y != 0) {
    return {cvars::custom_internal_display_resolution_x,
            cvars::custom_internal_display_resolution_y};
  }

  const auto resolution =
      kernel::Resolution(kernel_state()->xconfig()->ReadSetting<uint32_t>(
          kernel::XCONFIG_USER_CATEGORY,
          kernel::XCONFIG_USER_AV_COMPOSITE_SCREENSZ));

  return {resolution.width_, resolution.height_};
}

}  // namespace gpu
}  // namespace xe
