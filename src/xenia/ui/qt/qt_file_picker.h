/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_UI_QT_QT_FILE_PICKER_H_
#define XENIA_UI_QT_QT_FILE_PICKER_H_

#include "xenia/ui/file_picker.h"

namespace xe {
namespace ui {

class QtFilePicker final : public FilePicker {
 public:
  bool Show(Window* parent_window) override;
};

}  // namespace ui
}  // namespace xe

#endif  // XENIA_UI_QT_QT_FILE_PICKER_H_
