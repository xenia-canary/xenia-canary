/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <gtk/gtk.h>

#include "xenia/base/logging.h"
#include "xenia/base/system.h"
#include "xenia/base/threading.h"
#include "xenia/ui/native_crash_dialog.h"
#include "xenia/ui/window.h"
#include "xenia/ui/windowed_app_context.h"

namespace xe {
namespace ui {

// GTK may only be used on the UI thread, which may be blocked by whatever
// crashed, so it isn't waited for indefinitely.
static bool CallInUIThreadWithTimeout(WindowedAppContext& app_context,
                                      std::function<void()> function) {
  constexpr auto kTimeout = std::chrono::seconds(2);

  if (app_context.IsInUIThread()) {
    function();
    return true;
  }

  // Shared with the call, which may still run after the wait has timed out.
  std::shared_ptr<threading::Event> done =
      threading::Event::CreateManualResetEvent(false);

  if (!app_context.CallInUIThreadDeferred([function, done]() {
        function();
        done->Set();
      })) {
    return false;
  }

  return threading::Wait(done.get(), false, kTimeout) ==
         threading::WaitResult::kSuccess;
}

bool ShowPlatformNativeCrashDialog(const CrashReport& report,
                                   const Window* window) {
  std::string message = FormatNativeCrashDialogText(report);
  std::vector<std::string> buttons;

  // GTK only serves the clipboard while Xenia is running, so the details are
  // pasted while the dialog is still open. A clipboard manager may keep them
  // after that, through gtk_clipboard_store.
  if (window) {
    message.append(
        "\nPaste the copied details before closing this dialog. They may be "
        "lost once Xenia Canary closes.");
    buttons.push_back("Copy details");
  }

  buttons.push_back("Close");
  const size_t close_button = buttons.size() - 1;
  bool copied = false;

  while (true) {
    const int pressed =
        ShowMessageBox(SimpleMessageBoxType::Error, "Xenia Canary", message,
                       buttons, close_button);

    if (pressed < 0) {
      return false;
    }

    if (static_cast<size_t>(pressed) == close_button) {
      break;
    }

    // A message box closes on any button, so it's shown again after copying.
    const std::string text = FormatCrashReport(report);

    if (CallInUIThreadWithTimeout(window->app_context(), [text]() {
          gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD),
                                 text.c_str(), -1);
        })) {
      copied = true;
    } else {
      XELOGE("Copying the crash details timed out on the UI thread");
    }
  }

  if (copied) {
    CallInUIThreadWithTimeout(window->app_context(), []() {
      gtk_clipboard_store(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
    });
  }

  return true;
}

}  // namespace ui
}  // namespace xe
