/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_UI_QT_QT_VIRTUAL_KEY_H_
#define XENIA_UI_QT_QT_VIRTUAL_KEY_H_

#include "xenia/ui/virtual_key.h"

class QKeyEvent;

namespace xe {
namespace ui {

VirtualKey GetVirtualKey(const QKeyEvent& event);

VirtualKey GetPhysicalVirtualKey(const QKeyEvent& event);

bool IsCapsLockOn(const QKeyEvent& event);

}  // namespace ui
}  // namespace xe

#endif  // XENIA_UI_QT_QT_VIRTUAL_KEY_H_
