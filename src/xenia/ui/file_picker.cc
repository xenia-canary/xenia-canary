/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/ui/file_picker.h"

#include "xenia/ui/ui_factory.h"

namespace xe {
namespace ui {

std::unique_ptr<FilePicker> FilePicker::Create() {
  return UIFactory::Get().MakeFilePicker();
}

}  // namespace ui
}  // namespace xe
