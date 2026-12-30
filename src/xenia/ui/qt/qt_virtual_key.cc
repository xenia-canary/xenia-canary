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
#else
#include <linux/input-event-codes.h>
#endif

namespace xe {
namespace ui {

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

// The key on a US keyboard, as Qt only knows the character, which depends on
// the layout and Shift.
static VirtualKey GetPhysicalVirtualKey(uint32_t x11_keycode) {
  // X11 adds 8 to the codes of Linux.
  const uint32_t keycode = x11_keycode - 8;

  if (keycode >= KEY_1 && keycode <= KEY_9) {
    return OffsetVirtualKey(VirtualKey::k1, int(keycode - KEY_1));
  }

  struct Row {
    uint32_t first_keycode;
    std::string_view letters;
  };

  static constexpr Row kRows[] = {
      {KEY_Q, "QWERTYUIOP"},
      {KEY_A, "ASDFGHJKL"},
      {KEY_Z, "ZXCVBNM"},
  };

  for (const Row& row : kRows) {
    if (keycode >= row.first_keycode &&
        keycode < row.first_keycode + row.letters.size()) {
      return VirtualKey(row.letters[keycode - row.first_keycode]);
    }
  }

  switch (keycode) {
    case KEY_0:
      return VirtualKey::k0;
    case KEY_MINUS:
      return VirtualKey::kOemMinus;
    case KEY_EQUAL:
      return VirtualKey::kOemPlus;
    case KEY_LEFTBRACE:
      return VirtualKey::kOem4;
    case KEY_RIGHTBRACE:
      return VirtualKey::kOem6;
    case KEY_SEMICOLON:
      return VirtualKey::kOem1;
    case KEY_APOSTROPHE:
      return VirtualKey::kOem7;
    case KEY_GRAVE:
      return VirtualKey::kOem3;
    case KEY_BACKSLASH:
      return VirtualKey::kOem5;
    case KEY_COMMA:
      return VirtualKey::kOemComma;
    case KEY_DOT:
      return VirtualKey::kOemPeriod;
    case KEY_SLASH:
      return VirtualKey::kOem2;
    case KEY_102ND:
      return VirtualKey::kOem102;
    default:
      return VirtualKey::kNone;
  }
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
      return GetPhysicalVirtualKey(event.nativeScanCode());
  }
}

bool IsCapsLockOn(const QKeyEvent& event) {
  constexpr quint32 kX11LockMask = 1 << 1;
  return event.nativeModifiers() & kX11LockMask;
}

#endif

}  // namespace ui
}  // namespace xe
