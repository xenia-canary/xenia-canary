/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2020 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include <alloca.h>
#include <dlfcn.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/utsname.h>

#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "third_party/fmt/include/fmt/format.h"
#include "xenia/base/assert.h"
#include "xenia/base/logging.h"
#include "xenia/base/string.h"
#include "xenia/base/system.h"

#include <SDL3/SDL.h>

extern char** environ;

namespace xe {

void* LoadSDL3Library() {
  // The versioned soname is what the runtime package installs, the unversioned
  // name only exists with the development package.
  void* libsdl3 = dlopen("libSDL3.so.0", RTLD_LAZY | RTLD_LOCAL);
  if (!libsdl3) {
    libsdl3 = dlopen("libSDL3.so", RTLD_LAZY | RTLD_LOCAL);
  }
  return libsdl3;
}

namespace {
void OpenUrl(const std::string& url) {
  void* libsdl3 = LoadSDL3Library();
  if (!libsdl3) {
    XELOGE("Failed to open {}: {}", url, dlerror());
    return;
  }
  auto* pSDL_OpenURL =
      reinterpret_cast<decltype(SDL_OpenURL)*>(dlsym(libsdl3, "SDL_OpenURL"));
  auto* pSDL_GetError =
      reinterpret_cast<decltype(SDL_GetError)*>(dlsym(libsdl3, "SDL_GetError"));
  if (!pSDL_OpenURL) {
    XELOGE("Failed to open {}: SDL_OpenURL is unavailable", url);
  } else if (!pSDL_OpenURL(url.c_str())) {
    XELOGE("Failed to open {}: {}", url,
           pSDL_GetError ? pSDL_GetError() : "unknown error");
  }
  dlclose(libsdl3);
}
}  // namespace

void LaunchWebBrowser(const std::string_view url) { OpenUrl(std::string(url)); }

void LaunchFileExplorer(const std::filesystem::path& path) {
  std::error_code ec;
  OpenUrl(std::filesystem::absolute(path, ec).string());
}

bool RestartApplication() {
  std::ifstream cmdline_file("/proc/self/cmdline", std::ios::binary);
  if (!cmdline_file.is_open()) {
    return false;
  }
  std::vector<char> cmdline_bytes((std::istreambuf_iterator<char>(cmdline_file)),
                                  std::istreambuf_iterator<char>());
  std::vector<std::string> args;
  size_t start = 0;
  for (size_t i = 0; i < cmdline_bytes.size(); ++i) {
    if (cmdline_bytes[i] == '\0') {
      args.emplace_back(&cmdline_bytes[start], i - start);
      start = i + 1;
    }
  }
  if (args.empty()) {
    args.emplace_back("/proc/self/exe");
  }
  std::vector<char*> argv;
  argv.reserve(args.size() + 1);
  for (auto& arg : args) {
    argv.push_back(arg.data());
  }
  argv.push_back(nullptr);
  const pid_t child_pid = fork();
  if (child_pid < 0) {
    return false;
  }
  if (child_pid == 0) {
    execve("/proc/self/exe", argv.data(), environ);
    _exit(127);
  }
  return true;
}

void ShowSimpleMessageBox(SimpleMessageBoxType type, std::string_view message) {
  void* libsdl3 = LoadSDL3Library();
  assert_not_null(libsdl3);
  if (libsdl3) {
    auto* pSDL_ShowSimpleMessageBox =
        reinterpret_cast<decltype(SDL_ShowSimpleMessageBox)*>(
            dlsym(libsdl3, "SDL_ShowSimpleMessageBox"));
    assert_not_null(pSDL_ShowSimpleMessageBox);
    if (pSDL_ShowSimpleMessageBox) {
      SDL_MessageBoxFlags flags;
      const char* title;
      char* message_copy = reinterpret_cast<char*>(alloca(message.size() + 1));
      std::memcpy(message_copy, message.data(), message.size());
      message_copy[message.size()] = '\0';

      switch (type) {
        default:
        case SimpleMessageBoxType::Help:
          title = "Xenia Help";
          flags = SDL_MESSAGEBOX_INFORMATION;
          break;
        case SimpleMessageBoxType::Warning:
          title = "Xenia Warning";
          flags = SDL_MESSAGEBOX_WARNING;
          break;
        case SimpleMessageBoxType::Error:
          title = "Xenia Error";
          flags = SDL_MESSAGEBOX_ERROR;
          break;
      }
      pSDL_ShowSimpleMessageBox(flags, title, message_copy, NULL);
    }
    dlclose(libsdl3);
  }
}

int ShowMessageBox(SimpleMessageBoxType type, std::string_view title,
                   std::string_view message,
                   const std::vector<std::string>& buttons,
                   size_t default_button) {
  void* libsdl3 = LoadSDL3Library();

  if (!libsdl3) {
    return -1;
  }

  auto* pSDL_ShowMessageBox = reinterpret_cast<decltype(SDL_ShowMessageBox)*>(
      dlsym(libsdl3, "SDL_ShowMessageBox"));

  if (!pSDL_ShowMessageBox) {
    dlclose(libsdl3);
    return -1;
  }

  SDL_MessageBoxFlags flags = SDL_MESSAGEBOX_BUTTONS_LEFT_TO_RIGHT;

  switch (type) {
    case SimpleMessageBoxType::Help:
      flags |= SDL_MESSAGEBOX_INFORMATION;
      break;
    case SimpleMessageBoxType::Warning:
      flags |= SDL_MESSAGEBOX_WARNING;
      break;
    case SimpleMessageBoxType::Error:
      flags |= SDL_MESSAGEBOX_ERROR;
      break;
  }

  std::vector<SDL_MessageBoxButtonData> button_data;

  for (size_t i = 0; i < buttons.size(); ++i) {
    const SDL_MessageBoxButtonFlags button_flags =
        i == default_button ? SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT |
                                  SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT
                            : 0;
    button_data.push_back(
        {button_flags, static_cast<int>(i), buttons[i].c_str()});
  }

  const std::string title_string(title);
  const std::string message_string(message);

  const SDL_MessageBoxData data = {flags,
                                   nullptr,
                                   title_string.c_str(),
                                   message_string.c_str(),
                                   static_cast<int>(button_data.size()),
                                   button_data.data(),
                                   nullptr};

  int button_id = -1;

  if (!pSDL_ShowMessageBox(&data, &button_id)) {
    button_id = -1;
  } else if (button_id < 0) {
    button_id = static_cast<int>(default_button);
  }

  dlclose(libsdl3);
  return button_id;
}

static std::string GetDistributionName() {
  for (const char* path : {"/etc/os-release", "/usr/lib/os-release"}) {
    std::ifstream file(path);
    std::string line;

    while (std::getline(file, line)) {
      constexpr std::string_view kKey = "PRETTY_NAME=";

      if (!line.starts_with(kKey)) {
        continue;
      }

      std::string value = line.substr(kKey.size());

      if (value.size() >= 2 &&
          (value.front() == '"' || value.front() == '\'')) {
        value = value.substr(1, value.size() - 2);
      }

      if (!value.empty()) {
        return value;
      }
    }
  }

  return "Linux";
}

std::string GetPlatformDescription() {
  std::string description = GetDistributionName();

  utsname system_name;

  if (uname(&system_name) == 0) {
    description = fmt::format("{}, Linux {}", description, system_name.release);
  }

  const char* session_type = getenv("XDG_SESSION_TYPE");

  if (session_type && *session_type) {
    description = fmt::format("{}, {}", description, session_type);
  }

  return fmt::format("{}, {}", description, kBuildArchitectureName);
}

bool SetProcessPriorityClass(const uint32_t priority_class) { return true; }

bool IsUseNexusForGameBarEnabled() { return false; }
}  // namespace xe
