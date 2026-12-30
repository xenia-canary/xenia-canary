/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/ui/ui_factory.h"

#include <utility>

#include "xenia/base/assert.h"

namespace xe {
namespace ui {

static std::unique_ptr<UIFactory> ui_factory;

const UIFactory& UIFactory::Get() {
  assert_not_null(ui_factory);
  return *ui_factory;
}

void UIFactory::Set(std::unique_ptr<UIFactory> factory) {
  ui_factory = std::move(factory);
}

}  // namespace ui
}  // namespace xe
