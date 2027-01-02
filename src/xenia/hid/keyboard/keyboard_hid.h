/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_HID_KEYBOARD_KEYBOARD_HID_H_
#define XENIA_HID_KEYBOARD_KEYBOARD_HID_H_

#include <memory>

#include "xenia/hid/input_system.h"

namespace xe {
namespace hid {
namespace keyboard {

enum class KeyboardMode { Disabled, Enabled, Passthrough };

KeyboardMode GetKeyboardMode();
void SetKeyboardMode(KeyboardMode mode);
uint32_t GetKeyboardUserIndex();

std::unique_ptr<InputDriver> Create(xe::ui::Window* window,
                                    size_t window_z_order);

}  // namespace keyboard
}  // namespace hid
}  // namespace xe

#endif  // XENIA_HID_KEYBOARD_KEYBOARD_HID_H_
