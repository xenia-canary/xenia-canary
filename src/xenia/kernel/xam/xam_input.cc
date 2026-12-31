/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2022 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/base/logging.h"
#include "xenia/emulator.h"
#include "xenia/hid/input.h"
#include "xenia/hid/input_system.h"
#include "xenia/hid/raw_report.h"
#include "xenia/kernel/kernel_state.h"
#include "xenia/kernel/util/shim_utils.h"
#include "xenia/kernel/xam/xam_private.h"
#include "xenia/xbox.h"

DECLARE_bool(allow_mic_initialization);

namespace xe {
namespace kernel {
namespace xam {

using xe::hid::X_INPUT_CAPABILITIES;
using xe::hid::X_INPUT_CAPABILITIES_EX;
using xe::hid::X_INPUT_FLAG;
using xe::hid::X_INPUT_KEYSTROKE;
using xe::hid::X_INPUT_RAW_STATE;
using xe::hid::X_INPUT_STATE;
using xe::hid::X_INPUT_VIBRATION;
using xe::hid::X_USER_DEVICE_CLASS;
using xe::hid::X_USER_DEVICE_TYPE;

dword_result_t XAutomationpUnbindController_entry(dword_t user_index) {
  if (user_index >= XUserMaxUserCount) {
    return 0;
  }

  return 1;
}
DECLARE_XAM_EXPORT1(XAutomationpUnbindController, kInput, kStub);

void XamResetInactivity_entry() {
  // Do we need to do anything?
}
DECLARE_XAM_EXPORT1(XamResetInactivity, kInput, kStub);

dword_result_t XamEnableInactivityProcessing_entry(dword_t inactivity_index,
                                                   dword_t enable) {
  // Enables/disables screen saver and auto shutoff
  return X_ERROR_SUCCESS;
}
DECLARE_XAM_EXPORT1(XamEnableInactivityProcessing, kInput, kStub);

dword_result_t XamInputGetCapabilitiesEx_entry(
    dword_t unk, dword_t user_index, dword_t flags,
    pointer_t<X_INPUT_CAPABILITIES_EX> caps) {
  if (unk > 1) {
    return X_ERROR_NOT_SUPPORTED;
  }

  // Fail-safe check
  if (!caps) {
    return X_ERROR_BAD_ARGUMENTS;
  }

  caps.Zero();

  if ((flags & X_INPUT_FLAG::X_INPUT_FLAG_ANY_USER) != 0) {
    // should trap
  }

  if ((flags & 4) != 0) {
    // should trap
  }

  uint32_t actual_user_index = user_index;
  if ((actual_user_index & XUserIndexAny) == XUserIndexAny ||
      (flags & X_INPUT_FLAG::X_INPUT_FLAG_ANY_USER)) {
    // Always pin user to 0.
    actual_user_index = 0;
  }

  uint32_t actual_flags = flags;
  if (!flags) {
    actual_flags = X_INPUT_FLAG::X_INPUT_FLAG_GAMEPAD |
                   X_INPUT_FLAG::X_INPUT_FLAG_KEYBOARD;
  }

  auto input_system = kernel_state()->emulator()->input_system();
  auto lock = input_system->lock();
  return input_system->GetCapabilities(actual_user_index, actual_flags, caps);
}
DECLARE_XAM_EXPORT1(XamInputGetCapabilitiesEx, kInput, kSketchy);

// https://learn.microsoft.com/en-gb/windows/win32/api/xinput/nf-xinput-xinputgetcapabilities
dword_result_t XamInputGetCapabilities_entry(
    dword_t user_index, dword_t flags, pointer_t<X_INPUT_CAPABILITIES> caps) {
  X_HRESULT result;
  memset(caps, 0x0, sizeof(X_INPUT_CAPABILITIES));
  X_INPUT_CAPABILITIES_EX caps_ex = {};
  result = XamInputGetCapabilitiesEx_entry(1, user_index, flags, &caps_ex);
  if (!result) {
    std::memcpy(caps, &caps_ex, sizeof(X_INPUT_CAPABILITIES));
  }
  return result;
}
DECLARE_XAM_EXPORT1(XamInputGetCapabilities, kInput, kSketchy);

// Xenia's own UI is up: titles see idle controllers. A kernel test's
// KernelState may have no XamState.
static bool InputHiddenByUI() {
  auto xam_state = kernel_state()->xam_state();
  return xam_state && xam_state->IsUIActive();
}

// https://msdn.microsoft.com/en-us/library/windows/desktop/microsoft.directx_sdk.reference.xinputgetstate(v=vs.85).aspx
dword_result_t XamInputGetState_entry(dword_t user_index, dword_t flags,
                                      pointer_t<X_INPUT_STATE> input_state) {
  if (input_state) {
    memset((void*)input_state.host_address(), 0, sizeof(X_INPUT_STATE));
  }
  if (user_index >= XUserMaxUserCount) {
    return X_ERROR_DEVICE_NOT_CONNECTED;
  }

  if (InputHiddenByUI()) {
    // 58410A24
    X_INPUT_STATE discarded_state = {};
    auto input_system = kernel_state()->input_system();
    auto lock = input_system->lock();
    return input_system->GetState(
        user_index, !flags ? X_INPUT_FLAG::X_INPUT_FLAG_GAMEPAD : flags,
        &discarded_state);
  }

  // Games call this with a NULL state ptr, probably as a query.

  uint32_t actual_user_index = user_index;
  // chrispy: change this, logic is not right
  if ((actual_user_index & XUserIndexAny) == XUserIndexAny ||
      (flags & X_INPUT_FLAG::X_INPUT_FLAG_ANY_USER)) {
    // Always pin user to 0.
    actual_user_index = 0;
  }

  X_RESULT result;
  auto input_system = kernel_state()->input_system();
  {
    auto lock = input_system->lock();
    result = input_system->GetState(
        user_index, !flags ? X_INPUT_FLAG::X_INPUT_FLAG_GAMEPAD : flags,
        input_state);

    // A KernelState built for the kernel tests may have no XAM state.
    auto* xam_state = kernel_state()->xam_state();
    if (xam_state && input_state && result == X_ERROR_SUCCESS) {
      xam_state->ui_input_filter().FilterState(user_index, input_state);
    }
  }

  if (input_state && result == X_ERROR_SUCCESS) {
    if (auto patch = kernel_state()->xmp_volume_patch()) {
      patch->OnInputPoll(input_state->packet_number);
    }
  }

  return result;
}
DECLARE_XAM_EXPORT2(XamInputGetState, kInput, kImplemented, kHighFrequency);

// Reads (set = 0) or sends (set != 0) a raw XUSB report (X_INPUT_RAW_STATE).
// Derived from the disassembly of title 45410914's two call sites (title
// update 5: the read at 0x8284E570, the send at 0x8284EB04): r3 = user index,
// r4 = the flags word the title also passes to XamInputGetState and
// XamInputGetCapabilities for that slot (0 for its pads), r5 = 0 or 1,
// r6 = the buffer. The title reads raw reports only for the subtypes its own
// device table marks (drum kit and keyboard instrument among them), and what
// it does with each result is:
// - Read, 0: parses the report.
// - Read, 0x48F (X_ERROR_DEVICE_NOT_CONNECTED): closes the slot and skips
//   that user's pad data for the pass. So it is returned only for an empty
//   slot or a bad user index; every connected device answers, drum kits
//   included.
// - Read, any other code: keeps the slot and its old data, so other driver
//   errors are passed on as they are.
// - Send, 0x3E5 (X_ERROR_IO_PENDING): leaves the request pending; any other
//   code completes it.
// The report is built from the state GetState returns and carries its packet
// number, because the title rereads it only when XamInputGetState's packet
// number moved (see raw_report.h). All of this is what the caller expects,
// not observed console behaviour; how the console answers a short buffer or
// a send is not known.
// TODO(stone-ericm): Sends are accepted and dropped; no driver can send a
// raw report yet.
dword_result_t XamInputRawState_entry(dword_t user_index, dword_t flags,
                                      dword_t set,
                                      pointer_t<X_INPUT_RAW_STATE> raw_state) {
  if (user_index >= XUserMaxUserCount) {
    return X_ERROR_DEVICE_NOT_CONNECTED;
  }
  if (set) {
    return X_ERROR_SUCCESS;
  }
  if (!raw_state) {
    return X_ERROR_BAD_ARGUMENTS;
  }
  // data_length comes in as the capacity (the title passes 0x20). One too
  // small for the report gets the Win32 "buffer too small, nothing written"
  // code, which the title would treat as "keep the slot, no new data" (any
  // code but 0 and 0x48F); the title itself never passes one. Checked before
  // the device is read, so no state change is consumed.
  if (raw_state->data_length < xe::hid::kWiredRawReportLength) {
    return X_ERROR_INSUFFICIENT_BUFFER;
  }

  X_INPUT_RAW_STATE report = {};
  X_RESULT result;
  auto input_system = kernel_state()->input_system();
  {
    auto lock = input_system->lock();
    // As XamInputGetState, checked before the device is read; and under the
    // lock the UI filter uses, so a dialog that closes during the read can't
    // make it return the buttons that closed it.
    const bool hidden_by_ui = InputHiddenByUI();
    result = input_system->GetRawState(
        user_index, !flags ? X_INPUT_FLAG::X_INPUT_FLAG_GAMEPAD : flags,
        &report);
    if (result == X_ERROR_SUCCESS) {
      if (hidden_by_ui) {
        // As XamInputGetState: the title sees an idle device, packet 0.
        xe::hid::BuildWiredRawReport(X_INPUT_STATE{}, &report);
      } else if (auto* xam_state = kernel_state()->xam_state()) {
        // As XamInputGetState: the buttons that closed XAM UI stay hidden
        // until they are released.
        xam_state->ui_input_filter().FilterRawReport(user_index, &report);
      }
    }
  }
  if (result != X_ERROR_SUCCESS) {
    // The guest buffer is left as it was.
    return result;
  }
  std::memcpy(raw_state, &report, sizeof(report));
  return X_ERROR_SUCCESS;
}
DECLARE_XAM_EXPORT1(XamInputRawState, kInput, kSketchy);

// https://msdn.microsoft.com/en-us/library/windows/desktop/microsoft.directx_sdk.reference.xinputsetstate(v=vs.85).aspx
dword_result_t XamInputSetState_entry(
    dword_t user_index,
    dword_t flags, /* flags, as far as i can see, is not used*/
    pointer_t<X_INPUT_VIBRATION> vibration) {
  if (user_index >= XUserMaxUserCount) {
    return X_E_DEVICE_NOT_CONNECTED;
  }
  if (!vibration) {
    return X_ERROR_BAD_ARGUMENTS;
  }

  auto input_system = kernel_state()->emulator()->input_system();
  auto lock = input_system->lock();
  return input_system->SetState(user_index, vibration);
}
DECLARE_XAM_EXPORT1(XamInputSetState, kInput, kImplemented);

// https://learn.microsoft.com/en-gb/windows/win32/api/xinput/nf-xinput-xinputgetkeystroke
// Same as non-ex, just takes a pointer to user index.
dword_result_t XamInputGetKeystrokeEx_entry(
    lpdword_t user_index_ptr, dword_t flags,
    pointer_t<X_INPUT_KEYSTROKE> keystroke) {
  // user index = index or XUSER_INDEX_ANY
  // flags = XINPUT_FLAG_GAMEPAD (| _ANYUSER | _ANYDEVICE)

  if (!keystroke) {
    return X_ERROR_BAD_ARGUMENTS;
  }

  keystroke.Zero();

  uint32_t user_index = *user_index_ptr;
  auto input_system = kernel_state()->emulator()->input_system();
  auto lock = input_system->lock();
  if ((user_index & XUserIndexAny) == XUserIndexAny) {
    // Always pin user to 0.
    user_index = 0;
  }

  if (kernel_state()->xam_state()->IsUIActive()) {
    // 4D5307DC
    X_INPUT_STATE discarded_state = {};
    const auto result = input_system->GetState(
        user_index, !flags ? X_INPUT_FLAG::X_INPUT_FLAG_GAMEPAD : flags,
        &discarded_state);
    return result == X_ERROR_DEVICE_NOT_CONNECTED ? result : X_ERROR_EMPTY;
  }

  UIInputFilter& filter = kernel_state()->xam_state()->ui_input_filter();

  if (flags & X_INPUT_FLAG::X_INPUT_FLAG_ANY_USER) {
    // That flag means we should iterate over every connected controller and
    // check which one have pending request.
    auto result = X_ERROR_DEVICE_NOT_CONNECTED;
    for (uint32_t i = 0; i < XUserMaxUserCount; i++) {
      auto result = input_system->GetKeystroke(i, flags, keystroke);

      // Return result from first user that have pending request
      if (result == X_ERROR_SUCCESS &&
          !filter.ShouldDropKeystroke(input_system, *keystroke)) {
        *user_index_ptr = keystroke->user_index;
        return result;
      }
    }
    return result;
  }

  auto result = input_system->GetKeystroke(user_index, flags, keystroke);

  if (result == X_ERROR_SUCCESS &&
      filter.ShouldDropKeystroke(input_system, *keystroke)) {
    keystroke.Zero();
    return X_ERROR_EMPTY;
  }

  if (XSUCCEEDED(result)) {
    *user_index_ptr = keystroke->user_index;
  }
  return result;
}
DECLARE_XAM_EXPORT1(XamInputGetKeystrokeEx, kInput, kImplemented);

dword_result_t XamInputGetKeystroke_entry(
    dword_t user_index, dword_t flags, pointer_t<X_INPUT_KEYSTROKE> keystroke) {
  uint32_t actual_user_index = user_index;
  return XamInputGetKeystrokeEx_entry(&actual_user_index, flags, keystroke);
}
DECLARE_XAM_EXPORT1(XamInputGetKeystroke, kInput, kImplemented);

X_HRESULT_result_t XamUserGetDeviceContext_entry(dword_t user_index,
                                                 dword_t device_type,
                                                 lpdword_t out_ptr) {
  // Games check the result - usually with some masking.
  // If this function fails they assume zero, so let's fail AND
  // set zero just to be safe.
  *out_ptr = 0;
  if (kernel_state()->xam_state()->IsUserSignedIn(user_index) ||
      (user_index & XUserIndexAny) == XUserIndexAny) {
    if (device_type == X_USER_DEVICE_CLASS::DEVICE_CLASS_MIC &&
        cvars::allow_mic_initialization) {  // Microphone
      *out_ptr = X_USER_DEVICE_TYPE::DEVICE_TYPE_MIC_2;
    } else {
      *out_ptr = (uint32_t)user_index;
    }
    return X_E_SUCCESS;
  } else {
    return X_E_DEVICE_NOT_CONNECTED;
  }
}
DECLARE_XAM_EXPORT1(XamUserGetDeviceContext, kInput, kStub);

X_HRESULT_result_t XamInputNonControllerGetRawEx_entry(
    dword_t device_id, lpdword_t buffer_ptr, lpdword_t buffer_length_ptr,
    lpword_t state_ptr) {
  if (device_id != 5 && device_id != 6) {
    return X_ERROR_INVALID_PARAMETER;
  }
  if (!state_ptr || !buffer_length_ptr || !buffer_ptr) {
    return X_ERROR_INVALID_PARAMETER;
  }

  if (*buffer_length_ptr == 0 || *buffer_length_ptr > hid::kPortalBufferSize) {
    return X_ERROR_INVALID_PARAMETER;
  }

  auto portal = kernel_state()->emulator()->input_system()->GetPortal();
  if (!portal) {
    return X_ERROR_DEVICE_NOT_CONNECTED;
  }

  uint32_t bytes_read = *buffer_length_ptr;
  uint16_t state = 0;

  const auto result = portal->Read(
      {kernel_memory()->TranslateVirtual(buffer_ptr.guest_address()),
       *buffer_length_ptr},
      bytes_read, state);

  if (XSUCCEEDED(result)) {
    *buffer_length_ptr = bytes_read;
    *state_ptr = state;
  }
  return result;
}
DECLARE_XAM_EXPORT1(XamInputNonControllerGetRawEx, kInput, kSketchy);

X_HRESULT_result_t XamInputNonControllerSetRawEx_entry(dword_t device_id,
                                                       lpdword_t buffer_ptr,
                                                       dword_t buffer_length) {
  if (device_id != 5 && device_id != 6) {
    return X_ERROR_INVALID_PARAMETER;
  }
  if (!buffer_ptr || !buffer_length || buffer_length > hid::kPortalBufferSize) {
    return X_ERROR_INVALID_PARAMETER;
  }

  auto portal = kernel_state()->emulator()->input_system()->GetPortal();
  if (!portal) {
    return X_ERROR_DEVICE_NOT_CONNECTED;
  }

  return portal->Write(
      {kernel_memory()->TranslateVirtual(buffer_ptr.guest_address()),
       buffer_length});
}
DECLARE_XAM_EXPORT1(XamInputNonControllerSetRawEx, kInput, kSketchy);

X_HRESULT_result_t XamInputNonControllerGetRaw_entry(
    lpword_t state_ptr, lpdword_t buffer_length_ptr, lpdword_t buffer_ptr) {
  return XamInputNonControllerGetRawEx_entry(5, buffer_ptr, buffer_length_ptr,
                                             state_ptr);
}
DECLARE_XAM_EXPORT1(XamInputNonControllerGetRaw, kInput, kSketchy);

X_HRESULT_result_t XamInputNonControllerSetRaw_entry(dword_t buffer_length,
                                                     lpdword_t buffer_ptr) {
  // Normally there are handled separatelly with different first param, but
  // whatever.
  return XamInputNonControllerSetRawEx_entry(5, buffer_ptr, buffer_length);
}
DECLARE_XAM_EXPORT1(XamInputNonControllerSetRaw, kInput, kSketchy);

}  // namespace xam
}  // namespace kernel
}  // namespace xe

DECLARE_XAM_EMPTY_REGISTER_EXPORTS(Input);
