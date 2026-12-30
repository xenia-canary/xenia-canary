/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/apu/audio_system.h"

#include "third_party/catch/include/catch.hpp"

#include "xenia/apu/audio_driver.h"

namespace xe::kernel::test {
namespace {

// Behaves like a host with no audio output device.
class NoDeviceAudioSystem : public apu::AudioSystem {
 public:
  explicit NoDeviceAudioSystem(cpu::Processor* processor)
      : AudioSystem(processor) {}
  ~NoDeviceAudioSystem() override { Shutdown(); }

  std::string name() const override { return "no device"; }

  X_STATUS CreateDriver(size_t index, threading::Semaphore* semaphore,
                        apu::AudioDriver** out_driver) override {
    return X_STATUS_UNSUCCESSFUL;
  }
  apu::AudioDriver* CreateDriver(threading::Semaphore* semaphore,
                                 uint32_t frequency, uint32_t channels,
                                 bool need_format_conversion) override {
    return nullptr;
  }

  // What the audio worker waits for before each guest callback.
  bool TakeSlot(size_t index) {
    return threading::Wait(client_semaphores_[index].get(), false,
                           std::chrono::milliseconds(0)) ==
           threading::WaitResult::kSuccess;
  }
};

TEST_CASE("Audio client keeps running without an audio device",
          "[kernel][audio]") {
  Memory memory;
  REQUIRE(memory.Initialize());
  cpu::Processor processor(&memory, nullptr);
  NoDeviceAudioSystem audio(&processor);

  size_t index = SIZE_MAX;
  REQUIRE(audio.RegisterClient(1, 7, &index) == X_STATUS_SUCCESS);

  static float frame[apu::AudioDriver::kFrameSamplesMax] = {};
  size_t submitted = 0;
  while (submitted < 4 * apu::AudioSystem::kMaximumQueuedFrames &&
         audio.TakeSlot(index)) {
    audio.SubmitFrame(index, frame);
    ++submitted;
  }
  CHECK(submitted == 4 * apu::AudioSystem::kMaximumQueuedFrames);
}

}  // namespace
}  // namespace xe::kernel::test
