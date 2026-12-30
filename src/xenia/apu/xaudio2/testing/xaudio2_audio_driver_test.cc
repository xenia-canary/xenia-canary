/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/apu/xaudio2/xaudio2_audio_driver.h"

#include <atomic>
#include <chrono>
#include <thread>

#include "third_party/catch/include/catch.hpp"

#include "xenia/base/platform_win.h"

#include <Audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

namespace xe::apu::xaudio2::test {
namespace {

using namespace std::chrono_literals;
using Microsoft::WRL::ComPtr;
using xe::threading::Semaphore;
using xe::threading::WaitResult;

constexpr int kSlots = 64;

// Makes WASAPI report a removed device to this process only, by patching the
// methods XAudio2 calls on every processing pass. The system's audio devices
// are not touched.
class DeviceLoss {
 public:
  DeviceLoss() {
    com_initialized_ = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;
    WAVEFORMATEX* format = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
                                CLSCTX_ALL, IID_PPV_ARGS(&enumerator))) ||
        FAILED(
            enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device)) ||
        FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                &client_)) ||
        FAILED(client_->GetMixFormat(&format))) {
      return;
    }
    const HRESULT result = client_->Initialize(AUDCLNT_SHAREMODE_SHARED, 0,
                                               1000000, 0, format, nullptr);
    CoTaskMemFree(format);
    if (FAILED(result) ||
        FAILED(client_->GetService(IID_PPV_ARGS(&render_client_)))) {
      return;
    }
    original_padding_ = reinterpret_cast<GetCurrentPaddingFn>(
        Patch(client_.Get(), kGetCurrentPaddingSlot,
              reinterpret_cast<void*>(&GetCurrentPadding)));
    original_buffer_ = reinterpret_cast<GetBufferFn>(
        Patch(render_client_.Get(), kGetBufferSlot,
              reinterpret_cast<void*>(&GetBuffer)));
    available_ = true;
  }

  ~DeviceLoss() {
    if (available_) {
      Patch(client_.Get(), kGetCurrentPaddingSlot,
            reinterpret_cast<void*>(original_padding_));
      Patch(render_client_.Get(), kGetBufferSlot,
            reinterpret_cast<void*>(original_buffer_));
    }
    lost_ = false;
    render_client_.Reset();
    client_.Reset();
    if (com_initialized_) {
      CoUninitialize();
    }
  }

  bool available() const { return available_; }

  // Returns whether XAudio2 ran into the lost device.
  bool Trigger() {
    reported_ = false;
    lost_ = true;
    for (int i = 0; i < 200 && !reported_; ++i) {
      std::this_thread::sleep_for(5ms);
    }
    return reported_;
  }

 private:
  using GetCurrentPaddingFn = HRESULT(STDMETHODCALLTYPE*)(IAudioClient*,
                                                          UINT32*);
  using GetBufferFn = HRESULT(STDMETHODCALLTYPE*)(IAudioRenderClient*, UINT32,
                                                  BYTE**);
  static constexpr size_t kGetCurrentPaddingSlot = 6;
  static constexpr size_t kGetBufferSlot = 3;

  static HRESULT STDMETHODCALLTYPE GetCurrentPadding(IAudioClient* self,
                                                     UINT32* padding) {
    if (lost_) {
      reported_ = true;
      return AUDCLNT_E_DEVICE_INVALIDATED;
    }
    return original_padding_(self, padding);
  }

  static HRESULT STDMETHODCALLTYPE GetBuffer(IAudioRenderClient* self,
                                             UINT32 frames, BYTE** data) {
    if (lost_) {
      reported_ = true;
      return AUDCLNT_E_DEVICE_INVALIDATED;
    }
    return original_buffer_(self, frames, data);
  }

  static void* Patch(void* object, size_t slot, void* function) {
    void** entry = *reinterpret_cast<void***>(object) + slot;
    DWORD protection;
    REQUIRE(VirtualProtect(entry, sizeof(*entry), PAGE_READWRITE, &protection));
    void* original = InterlockedExchangePointer(entry, function);
    VirtualProtect(entry, sizeof(*entry), protection, &protection);
    return original;
  }

  static inline std::atomic<bool> lost_ = false;
  static inline std::atomic<bool> reported_ = false;
  static inline GetCurrentPaddingFn original_padding_ = nullptr;
  static inline GetBufferFn original_buffer_ = nullptr;

  bool com_initialized_ = false;
  bool available_ = false;
  ComPtr<IAudioClient> client_;
  ComPtr<IAudioRenderClient> render_client_;
};

float silence[AudioDriver::kFrameSamplesMax] = {};

// Submits a frame for each free slot, as the audio worker does.
int SubmitFrames(AudioDriver& driver, Semaphore* slots, int count) {
  for (int i = 0; i < count; ++i) {
    if (xe::threading::Wait(slots, false, 1000ms) != WaitResult::kSuccess) {
      return i;
    }
    driver.SubmitFrame(silence);
  }
  return count;
}

int TakeSlots(Semaphore* slots, std::chrono::milliseconds timeout) {
  int taken = 0;
  while (taken <= kSlots &&
         xe::threading::Wait(slots, false, timeout) == WaitResult::kSuccess) {
    ++taken;
  }
  return taken;
}

TEST_CASE("XAudio2 driver keeps returning slots after losing its device",
          "[apu][xaudio2]") {
  DeviceLoss device_loss;
  if (!device_loss.available()) {
    WARN("Skipped: this system has no usable audio output device");
    return;
  }
  auto slots = Semaphore::Create(kSlots, kSlots);
  REQUIRE(slots);
  XAudio2AudioDriver driver(slots.get());
  if (!driver.Initialize()) {
    driver.Shutdown();
    WARN("Skipped: XAudio2 can't be initialized");
    return;
  }

  // Results are checked after Shutdown, which must run in any case.
  const int submitted_before_loss = SubmitFrames(driver, slots.get(), 100);
  bool lost = false;
  int submitted_after_loss = 200;
  int returned_while_paused = 0;
  int expected_returned = 0;
  int returned = 0;

  SECTION("while playing") {
    lost = device_loss.Trigger();
    submitted_after_loss = SubmitFrames(driver, slots.get(), 200);
    // Each slot comes back exactly once.
    expected_returned = kSlots;
    returned = TakeSlots(slots.get(), 200ms);
  }
  SECTION("while paused") {
    // Wait for all frames to be played, keeping the slots.
    TakeSlots(slots.get(), 200ms);
    driver.Pause();
    driver.SubmitFrame(silence);
    driver.SubmitFrame(silence);
    lost = device_loss.Trigger();
    driver.SubmitFrame(silence);
    returned_while_paused = TakeSlots(slots.get(), 100ms);
    driver.Resume();
    expected_returned = 3;
    returned = TakeSlots(slots.get(), 200ms);
  }
  SECTION("right before shutdown") { lost = device_loss.Trigger(); }
  driver.Shutdown();

  CHECK(submitted_before_loss == 100);
  CHECK(lost);
  CHECK(submitted_after_loss == 200);
  CHECK(returned_while_paused == 0);
  CHECK(returned == expected_returned);
}

}  // namespace
}  // namespace xe::apu::xaudio2::test
