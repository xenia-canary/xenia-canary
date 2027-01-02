/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/ui/qt/qt_virtual_key.h"

#include <QKeyEvent>

#include <cstdint>
#include <string_view>

#include "xenia/base/platform.h"

#if XE_PLATFORM_WIN32
#include "xenia/base/platform_win.h"
#endif

namespace xe {
namespace ui {

// Windows and Linux have the same codes for these keys, except for Enter on the
// number pad.
enum ScanCode : uint32_t {
  kScanCode1 = 0x02,
  kScanCodeMinus = 0x0C,
  kScanCodeEqual = 0x0D,
  kScanCodeQ = 0x10,
  kScanCodeLeftBracket = 0x1A,
  kScanCodeRightBracket = 0x1B,
  kScanCodeA = 0x1E,
  kScanCodeSemicolon = 0x27,
  kScanCodeApostrophe = 0x28,
  kScanCodeGrave = 0x29,
  kScanCodeBackslash = 0x2B,
  kScanCodeZ = 0x2C,
  kScanCodeComma = 0x33,
  kScanCodePeriod = 0x34,
  kScanCodeSlash = 0x35,
  kScanCodeNumpad7 = 0x47,
  kScanCodeNumpad8 = 0x48,
  kScanCodeNumpad9 = 0x49,
  kScanCodeNumpad4 = 0x4B,
  kScanCodeNumpad5 = 0x4C,
  kScanCodeNumpad6 = 0x4D,
  kScanCodeNumpad1 = 0x4F,
  kScanCodeNumpad2 = 0x50,
  kScanCodeNumpad3 = 0x51,
  kScanCodeNumpad0 = 0x52,
  kScanCodeNumpadDecimal = 0x53,
  kScanCode102nd = 0x56,
#if XE_PLATFORM_WIN32
  kScanCodeNumpadEnter = 0xE01C,
#else
  kScanCodeNumpadEnter = 0x60,
#endif
};

// The key on a US keyboard.
static VirtualKey TranslateScanCode(const QKeyEvent& event) {
#if XE_PLATFORM_WIN32
  const uint32_t scan_code = event.nativeScanCode();
#else
  // X11 adds 8 to the codes of Linux.
  const uint32_t scan_code = event.nativeScanCode() - 8;
#endif

  struct Row {
    uint32_t first_scan_code;
    std::string_view keys;
  };

  static constexpr Row kRows[] = {
      {kScanCode1, "1234567890"},
      {kScanCodeQ, "QWERTYUIOP"},
      {kScanCodeA, "ASDFGHJKL"},
      {kScanCodeZ, "ZXCVBNM"},
  };

  for (const Row& row : kRows) {
    if (scan_code >= row.first_scan_code &&
        scan_code < row.first_scan_code + row.keys.size()) {
      return VirtualKey(row.keys[scan_code - row.first_scan_code]);
    }
  }

  switch (scan_code) {
    case kScanCodeMinus:
      return VirtualKey::kOemMinus;
    case kScanCodeEqual:
      return VirtualKey::kOemPlus;
    case kScanCodeLeftBracket:
      return VirtualKey::kOem4;
    case kScanCodeRightBracket:
      return VirtualKey::kOem6;
    case kScanCodeSemicolon:
      return VirtualKey::kOem1;
    case kScanCodeApostrophe:
      return VirtualKey::kOem7;
    case kScanCodeGrave:
      return VirtualKey::kOem3;
    case kScanCodeBackslash:
      return VirtualKey::kOem5;
    case kScanCodeComma:
      return VirtualKey::kOemComma;
    case kScanCodePeriod:
      return VirtualKey::kOemPeriod;
    case kScanCodeSlash:
      return VirtualKey::kOem2;
    case kScanCode102nd:
      return VirtualKey::kOem102;
    case kScanCodeNumpad7:
      return VirtualKey::kNumpad7;
    case kScanCodeNumpad8:
      return VirtualKey::kNumpad8;
    case kScanCodeNumpad9:
      return VirtualKey::kNumpad9;
    case kScanCodeNumpad4:
      return VirtualKey::kNumpad4;
    case kScanCodeNumpad5:
      return VirtualKey::kNumpad5;
    case kScanCodeNumpad6:
      return VirtualKey::kNumpad6;
    case kScanCodeNumpad1:
      return VirtualKey::kNumpad1;
    case kScanCodeNumpad2:
      return VirtualKey::kNumpad2;
    case kScanCodeNumpad3:
      return VirtualKey::kNumpad3;
    case kScanCodeNumpad0:
      return VirtualKey::kNumpad0;
    case kScanCodeNumpadDecimal:
      return VirtualKey::kDecimal;
    case kScanCodeNumpadEnter:
      return VirtualKey::kSeparator;
    default:
      return VirtualKey::kNone;
  }
}

VirtualKey GetPhysicalVirtualKey(const QKeyEvent& event) {
  const VirtualKey physical_key = TranslateScanCode(event);

  return physical_key != VirtualKey::kNone ? physical_key
                                           : GetVirtualKey(event);
}

#if XE_PLATFORM_WIN32

VirtualKey GetVirtualKey(const QKeyEvent& event) {
  return VirtualKey(event.nativeVirtualKey());
}

bool IsCapsLockOn(const QKeyEvent& event) {
  return GetKeyState(VK_CAPITAL) & 0x1;
}

#else

static VirtualKey OffsetVirtualKey(VirtualKey first, int offset) {
  return VirtualKey(uint16_t(first) + offset);
}

VirtualKey GetVirtualKey(const QKeyEvent& event) {
  const int key = event.key();

  if (event.modifiers() & Qt::KeypadModifier) {
    if (key >= Qt::Key_0 && key <= Qt::Key_9) {
      return OffsetVirtualKey(VirtualKey::kNumpad0, key - Qt::Key_0);
    }

    switch (key) {
      case Qt::Key_Asterisk:
        return VirtualKey::kMultiply;
      case Qt::Key_Plus:
        return VirtualKey::kAdd;
      case Qt::Key_Minus:
        return VirtualKey::kSubtract;
      case Qt::Key_Slash:
        return VirtualKey::kDivide;
      case Qt::Key_Period:
      case Qt::Key_Comma:
        return VirtualKey::kDecimal;
      default:
        break;
    }
  }

  if (key >= Qt::Key_A && key <= Qt::Key_Z) {
    return OffsetVirtualKey(VirtualKey::kA, key - Qt::Key_A);
  }

  if (key >= Qt::Key_F1 && key <= Qt::Key_F24) {
    return OffsetVirtualKey(VirtualKey::kF1, key - Qt::Key_F1);
  }

  switch (key) {
    case Qt::Key_Escape:
      return VirtualKey::kEscape;
    case Qt::Key_Tab:
      return VirtualKey::kTab;
    case Qt::Key_Backtab:
      return VirtualKey::kTab;
    case Qt::Key_Backspace:
      return VirtualKey::kBack;
    case Qt::Key_Return:
      return VirtualKey::kReturn;
    case Qt::Key_Enter:
      return VirtualKey::kReturn;
    case Qt::Key_Insert:
      return VirtualKey::kInsert;
    case Qt::Key_Delete:
      return VirtualKey::kDelete;
    case Qt::Key_Pause:
      return VirtualKey::kPause;
    case Qt::Key_Cancel:
      return VirtualKey::kCancel;
    case Qt::Key_Print:
      return VirtualKey::kSnapshot;
    case Qt::Key_SysReq:
      return VirtualKey::kSnapshot;
    case Qt::Key_Clear:
      return VirtualKey::kClear;
    case Qt::Key_Home:
      return VirtualKey::kHome;
    case Qt::Key_End:
      return VirtualKey::kEnd;
    case Qt::Key_Left:
      return VirtualKey::kLeft;
    case Qt::Key_Up:
      return VirtualKey::kUp;
    case Qt::Key_Right:
      return VirtualKey::kRight;
    case Qt::Key_Down:
      return VirtualKey::kDown;
    case Qt::Key_PageUp:
      return VirtualKey::kPrior;
    case Qt::Key_PageDown:
      return VirtualKey::kNext;
    case Qt::Key_Shift:
      return VirtualKey::kShift;
    case Qt::Key_Control:
      return VirtualKey::kControl;
    case Qt::Key_Alt:
      return VirtualKey::kMenu;
    case Qt::Key_AltGr:
      return VirtualKey::kMenu;
    case Qt::Key_CapsLock:
      return VirtualKey::kCapital;
    case Qt::Key_NumLock:
      return VirtualKey::kNumLock;
    case Qt::Key_ScrollLock:
      return VirtualKey::kScroll;
    case Qt::Key_Meta:
      return VirtualKey::kLWin;
    case Qt::Key_Super_L:
      return VirtualKey::kLWin;
    case Qt::Key_Super_R:
      return VirtualKey::kRWin;
    case Qt::Key_Menu:
      return VirtualKey::kApps;
    case Qt::Key_Space:
      return VirtualKey::kSpace;
    case Qt::Key_VolumeMute:
      return VirtualKey::kVolumeMute;
    case Qt::Key_VolumeDown:
      return VirtualKey::kVolumeDown;
    case Qt::Key_VolumeUp:
      return VirtualKey::kVolumeUp;
    case Qt::Key_MediaNext:
      return VirtualKey::kMediaNextTrack;
    case Qt::Key_MediaPrevious:
      return VirtualKey::kMediaPrevTrack;
    case Qt::Key_MediaStop:
      return VirtualKey::kMediaStop;
    case Qt::Key_MediaPlay:
      return VirtualKey::kMediaPlayPause;
    case Qt::Key_MediaPause:
      return VirtualKey::kMediaPlayPause;
    case Qt::Key_MediaTogglePlayPause:
      return VirtualKey::kMediaPlayPause;
    default:
      // Qt only knows the character, which depends on the layout and Shift.
      return TranslateScanCode(event);
  }
}

bool IsCapsLockOn(const QKeyEvent& event) {
  constexpr quint32 kX11LockMask = 1 << 1;
  return event.nativeModifiers() & kX11LockMask;
}

#endif

}  // namespace ui
}  // namespace xe
