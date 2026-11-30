/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/ui/desktop_entry_gtk.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

#include <gdk/gdk.h>
#include <glib.h>

#include "third_party/fmt/include/fmt/format.h"
#include "xenia/base/cvar.h"
#include "xenia/base/filesystem.h"
#include "xenia/base/logging.h"

#include "embedded_icon.h"

DEFINE_bool(desktop_entry, true,
            "Write a hidden .desktop file and icon to the user's data folder, "
            "so desktops such as GNOME show Xenia's icon for its window.",
            "General");

namespace xe {
namespace ui {

constexpr std::string_view kWindowClass = "xenia_canary";

// Shell-quotes an Exec argument and doubles the % and \ escape characters.
static std::string QuoteExecArgument(const std::string& argument) {
  gchar* shell_quoted = g_shell_quote(argument.c_str());
  std::string quoted;

  for (const gchar* c = shell_quoted; *c; ++c) {
    if (*c == '%' || *c == '\\') {
      quoted += *c;
    }

    quoted += *c;
  }

  g_free(shell_quoted);
  return quoted;
}

// Writes through a temporary file so desktops watching the folder never read
// it half written.
static bool WriteFileIfChanged(const std::filesystem::path& path,
                               std::string_view contents) {
  {
    std::ifstream existing_file(path, std::ios::binary);

    if (existing_file) {
      const std::string existing(
          (std::istreambuf_iterator<char>(existing_file)),
          std::istreambuf_iterator<char>());

      if (existing == contents) {
        return true;
      }
    }
  }

  if (xe::filesystem::CreateFolder(path.parent_path())) {
    return false;
  }

  std::filesystem::path temp_path = path;
  temp_path += ".tmp";

  {
    std::ofstream file(temp_path, std::ios::binary | std::ios::trunc);
    file.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    file.close();

    if (!file) {
      std::error_code ec;
      std::filesystem::remove(temp_path, ec);
      return false;
    }
  }

  std::error_code ec;
  std::filesystem::rename(temp_path, path, ec);

  if (ec) {
    std::filesystem::remove(temp_path, ec);
    return false;
  }

  return true;
}

static const embedded_icon::Asset* FindLargestIcon() {
  for (size_t i = 0; i < embedded_icon::kAllCount; ++i) {
    if (std::string_view(embedded_icon::kAll[i].name) == "256.png") {
      return &embedded_icon::kAll[i];
    }
  }

  return nullptr;
}

void InstallDesktopEntry() {
  // GTK names the window class after argv[0], which is AppRun.wrapped in an
  // AppImage.
  const std::string window_class(kWindowClass);
  g_set_prgname(window_class.c_str());
  gdk_set_program_class(window_class.c_str());

  if (!cvars::desktop_entry) {
    return;
  }

  const char* appimage = std::getenv("APPIMAGE");
  const std::filesystem::path executable =
      appimage && appimage[0] == '/' ? std::filesystem::path(appimage)
                                     : xe::filesystem::GetExecutablePath();
  const embedded_icon::Asset* icon = FindLargestIcon();

  if (executable.empty() || !icon) {
    return;
  }

  const std::filesystem::path data_folder = xe::filesystem::GetUserFolder();
  const std::filesystem::path icon_path = data_folder / "icons" / "hicolor" /
                                          "256x256" / "apps" /
                                          (window_class + ".png");

  if (!WriteFileIfChanged(
          icon_path, std::string_view(reinterpret_cast<const char*>(icon->data),
                                      icon->size))) {
    XELOGW("Failed to write the desktop icon {}", icon_path);
    return;
  }

  // Hidden, so it doesn't add a second Xenia to the application menu.
  const std::string entry = fmt::format(
      "[Desktop Entry]\n"
      "Type=Application\n"
      "Name=Xenia Canary\n"
      "Exec={} %f\n"
      "Icon={}\n"
      "StartupWMClass={}\n"
      "NoDisplay=true\n",
      QuoteExecArgument(executable.string()), icon_path.string(), window_class);
  const std::filesystem::path entry_path =
      data_folder / "applications" / (window_class + "-window.desktop");

  if (!WriteFileIfChanged(entry_path, entry)) {
    XELOGW("Failed to write the desktop entry {}", entry_path);
  }
}

}  // namespace ui
}  // namespace xe
