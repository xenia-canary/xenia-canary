/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include <algorithm>
#include <cstring>
#include <iterator>
#include <string>

#include "xenia/base/platform_win.h"
#include "xenia/base/string.h"
#include "xenia/ui/native_crash_dialog.h"
#include "xenia/ui/window_win.h"

#include <commctrl.h>

namespace xe {
namespace ui {

constexpr int kCopyButtonId = 100;

struct TaskDialogState {
  std::u16string report_text;
  HWND center_over = nullptr;
};

// Not made the owner, as the dialog may be shown from another thread than the
// window's, and owning it would make the dialog wait on a possibly blocked UI
// thread. Moved over the window instead, within its monitor's work area.
static void CenterOverWindow(HWND dialog, HWND window) {
  if (!window || !IsWindow(window) || IsIconic(window)) {
    return;
  }

  RECT window_rect, dialog_rect;

  if (!GetWindowRect(window, &window_rect) ||
      !GetWindowRect(dialog, &dialog_rect)) {
    return;
  }

  const LONG dialog_width = dialog_rect.right - dialog_rect.left;
  const LONG dialog_height = dialog_rect.bottom - dialog_rect.top;

  LONG x = window_rect.left +
           (window_rect.right - window_rect.left - dialog_width) / 2;
  LONG y = window_rect.top +
           (window_rect.bottom - window_rect.top - dialog_height) / 2;

  MONITORINFO monitor_info = {};
  monitor_info.cbSize = sizeof(monitor_info);

  if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST),
                      &monitor_info)) {
    const RECT& work = monitor_info.rcWork;
    x = std::max(work.left, std::min(x, work.right - dialog_width));
    y = std::max(work.top, std::min(y, work.bottom - dialog_height));
  }

  SetWindowPos(dialog, nullptr, x, y, 0, 0,
               SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static bool CopyToClipboard(HWND owner, const std::u16string& text) {
  if (!OpenClipboard(owner)) {
    return false;
  }

  EmptyClipboard();

  const size_t size = (text.size() + 1) * sizeof(char16_t);
  HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, size);
  bool copied = false;

  if (memory) {
    void* data = GlobalLock(memory);

    if (data) {
      std::memcpy(data, text.c_str(), size);
      GlobalUnlock(memory);
      copied = SetClipboardData(CF_UNICODETEXT, memory) != nullptr;
    }

    // The clipboard owns the memory only once SetClipboardData succeeds.
    if (!copied) {
      GlobalFree(memory);
    }
  }

  CloseClipboard();
  return copied;
}

static HRESULT CALLBACK TaskDialogCallback(HWND hwnd, UINT notification,
                                           WPARAM wparam, LPARAM,
                                           LONG_PTR ref_data) {
  const auto* state = reinterpret_cast<const TaskDialogState*>(ref_data);

  switch (notification) {
    case TDN_CREATED: {
      // The caption otherwise repeats the main error icon.
      const HINSTANCE instance = GetModuleHandleW(nullptr);
      const auto small_icon = static_cast<HICON>(LoadImageW(
          instance, L"MAINICON", IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
          GetSystemMetrics(SM_CYSMICON), LR_SHARED));
      const auto big_icon = static_cast<HICON>(LoadImageW(
          instance, L"MAINICON", IMAGE_ICON, GetSystemMetrics(SM_CXICON),
          GetSystemMetrics(SM_CYICON), LR_SHARED));

      if (small_icon) {
        SendMessageW(hwnd, WM_SETICON, ICON_SMALL,
                     reinterpret_cast<LPARAM>(small_icon));
      }

      if (big_icon) {
        SendMessageW(hwnd, WM_SETICON, ICON_BIG,
                     reinterpret_cast<LPARAM>(big_icon));
      }

      CenterOverWindow(hwnd, state->center_over);
      SetForegroundWindow(hwnd);
      break;
    }
    case TDN_BUTTON_CLICKED:
      if (wparam == kCopyButtonId) {
        CopyToClipboard(hwnd, state->report_text);
        // Keep the dialog open so the details can still be read.
        return S_FALSE;
      }
      break;
  }

  return S_OK;
}

bool ShowPlatformNativeCrashDialog(const CrashReport& report,
                                   const Window* window) {
  // Resolved at runtime because TaskDialogIndirect only exists in Common
  // Controls 6, which only executables with the app manifest get. Importing it
  // would stop the others from loading.
  HMODULE comctl32 = GetModuleHandleW(L"comctl32.dll");

  if (!comctl32) {
    comctl32 = LoadLibraryW(L"comctl32.dll");
  }

  if (!comctl32) {
    return false;
  }

  const auto task_dialog_indirect =
      reinterpret_cast<decltype(&TaskDialogIndirect)>(
          GetProcAddress(comctl32, "TaskDialogIndirect"));

  if (!task_dialog_indirect) {
    return false;
  }

  const std::u16string heading = xe::to_utf16(report.heading);
  const std::u16string content =
      xe::to_utf16(FormatNativeCrashDialogBody(report));
  const std::u16string dump = xe::to_utf16(report.dump);
  TaskDialogState state;
  state.report_text = xe::to_utf16(FormatCrashReport(report));

  if (window) {
    state.center_over = static_cast<const Win32Window*>(window)->hwnd();
  }

  const TASKDIALOG_BUTTON buttons[] = {
      {kCopyButtonId, L"Copy details"},
  };

  TASKDIALOGCONFIG config = {};
  config.cbSize = sizeof(config);
  config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT;
  config.dwCommonButtons = TDCBF_CLOSE_BUTTON;
  config.pszWindowTitle = L"Xenia Canary";
  config.pszMainIcon = TD_ERROR_ICON;
  config.pszMainInstruction = reinterpret_cast<LPCWSTR>(heading.c_str());
  config.pszContent = reinterpret_cast<LPCWSTR>(content.c_str());
  config.cButtons = static_cast<UINT>(std::size(buttons));
  config.pButtons = buttons;
  config.nDefaultButton = IDCLOSE;
  config.pfCallback = TaskDialogCallback;
  config.lpCallbackData = reinterpret_cast<LONG_PTR>(&state);

  if (!dump.empty()) {
    config.pszExpandedInformation = reinterpret_cast<LPCWSTR>(dump.c_str());
    config.pszExpandedControlText = L"Hide crash dump";
    config.pszCollapsedControlText = L"Show crash dump";
    config.dwFlags |= TDF_EXPAND_FOOTER_AREA;
  }

  return SUCCEEDED(task_dialog_indirect(&config, nullptr, nullptr, nullptr));
}

}  // namespace ui
}  // namespace xe
