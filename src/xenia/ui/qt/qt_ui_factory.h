/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_UI_QT_QT_UI_FACTORY_H_
#define XENIA_UI_QT_QT_UI_FACTORY_H_

#include <memory>

#include "xenia/ui/ui_factory.h"

namespace xe {
namespace ui {

std::unique_ptr<UIFactory> CreateQtUIFactory();

}  // namespace ui
}  // namespace xe

#endif  // XENIA_UI_QT_QT_UI_FACTORY_H_
