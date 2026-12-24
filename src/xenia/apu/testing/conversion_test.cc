/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include <array>
#include <cstddef>

#include "xenia/apu/conversion.h"
#include "xenia/base/byte_order.h"

#include "third_party/catch/include/catch.hpp"

namespace xe::apu::test {

constexpr size_t kSamples = 256;
constexpr size_t kInputChannels = 6;

// Guest frames are planar and big-endian, in the order the console submits
// them.
enum GuestChannel : size_t { kFL, kFR, kFC, kLFE, kBL, kBR };

using GuestFrame = std::array<float, kInputChannels * kSamples>;
using StereoFrame = std::array<float, 2 * kSamples>;

// Different for every sample, to catch samples ending up out of order.
static float SampleValue(size_t sample) {
  return static_cast<float>(sample + 1) / kSamples;
}

static GuestFrame MakeFrameWithOnly(GuestChannel channel) {
  GuestFrame frame = {};
  for (size_t i = 0; i < kSamples; ++i) {
    frame[channel * kSamples + i] = xe::byte_swap(SampleValue(i));
  }
  return frame;
}

TEST_CASE("5.1 to stereo keeps every channel on its own side",
          "[apu_conversion]") {
  struct Gains {
    GuestChannel channel;
    float left;
    float right;
  };
  const Gains gains = GENERATE(Gains{kFL, 0.4f, 0.0f}, Gains{kFR, 0.0f, 0.4f},
                               Gains{kFC, 0.2f, 0.2f}, Gains{kLFE, 0.0f, 0.0f},
                               Gains{kBL, 0.4f, 0.0f}, Gains{kBR, 0.0f, 0.4f});
  // The generic version is what other architectures than x86-64 use.
  const auto convert =
      GENERATE(&conversion::sequential_6_BE_to_interleaved_2_LE,
               &conversion::_generic_sequential_6_BE_to_interleaved_2_LE);

  const GuestFrame input = MakeFrameWithOnly(gains.channel);
  StereoFrame output;
  output.fill(-1.0f);
  convert(output.data(), input.data(), kSamples);

  CAPTURE(static_cast<size_t>(gains.channel));
  for (size_t i = 0; i < kSamples; ++i) {
    CAPTURE(i);
    REQUIRE(output[i * 2] == Approx(SampleValue(i) * gains.left));
    REQUIRE(output[i * 2 + 1] == Approx(SampleValue(i) * gains.right));
  }
}

TEST_CASE("5.1 interleaving keeps the channel order", "[apu_conversion]") {
  GuestFrame input;
  for (size_t channel = 0; channel < kInputChannels; ++channel) {
    for (size_t i = 0; i < kSamples; ++i) {
      input[channel * kSamples + i] =
          xe::byte_swap(static_cast<float>(channel) + SampleValue(i) * 0.5f);
    }
  }

  GuestFrame output = {};
  conversion::sequential_6_BE_to_interleaved_6_LE(output.data(), input.data(),
                                                  kSamples);

  for (size_t i = 0; i < kSamples; ++i) {
    for (size_t channel = 0; channel < kInputChannels; ++channel) {
      CAPTURE(i, channel);
      REQUIRE(output[i * kInputChannels + channel] ==
              static_cast<float>(channel) + SampleValue(i) * 0.5f);
    }
  }
}

}  // namespace xe::apu::test
