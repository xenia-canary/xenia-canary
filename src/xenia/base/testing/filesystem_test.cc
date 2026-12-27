/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include "xenia/base/filesystem.h"
#include "xenia/base/platform.h"

#include "third_party/catch/include/catch.hpp"

namespace xe::base::test {

using xe::filesystem::FileInfo;

namespace {

// A new directory of our own under the system temp directory, removed with
// the test. The name is random so concurrent runs do not share or delete each
// other's directories.
class ScratchDir {
 public:
  ScratchDir() {
    std::error_code ec;
    auto temp = std::filesystem::temp_directory_path(ec);
    std::random_device rng;
    for (int attempt = 0; attempt < 16; ++attempt) {
      auto candidate =
          temp / ("xenia_filesystem_test_" + std::to_string(rng()) + "_" +
                  std::to_string(rng()));
      // create_directory returns false if the directory already existed.
      if (std::filesystem::create_directory(candidate, ec)) {
        path_ = std::move(candidate);
        return;
      }
    }
  }
  ~ScratchDir() {
    if (path_.empty()) {
      return;
    }
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
  }

  const std::filesystem::path& path() const { return path_; }

 private:
  std::filesystem::path path_;
};

const FileInfo* Find(const std::vector<FileInfo>& infos,
                     const std::string& name) {
  for (const auto& info : infos) {
    if (info.name == name) {
      return &info;
    }
  }
  return nullptr;
}

#if XE_PLATFORM_LINUX
class ScopedEnv {
 public:
  ScopedEnv(const char* name, const char* value) : name_(name) {
    if (const char* old_value = std::getenv(name)) {
      old_value_ = old_value;
    }

    if (value) {
      setenv(name, value, 1);
    } else {
      unsetenv(name);
    }
  }

  ~ScopedEnv() {
    if (old_value_) {
      setenv(name_, old_value_->c_str(), 1);
    } else {
      unsetenv(name_);
    }
  }

 private:
  const char* name_;
  std::optional<std::string> old_value_;
};
#endif  // XE_PLATFORM_LINUX

}  // namespace

TEST_CASE("List Files", "[filesystem]") {
  ScratchDir scratch;
  REQUIRE(std::filesystem::exists(scratch.path()));

  std::error_code ec;
  std::filesystem::create_directory(scratch.path() / "a_directory", ec);
  REQUIRE(!ec);
  {
    std::ofstream file(scratch.path() / "a_file");
    file << "1234";
  }

  SECTION("a directory and a file are told apart") {
    auto infos = xe::filesystem::ListFiles(scratch.path());
    const auto* dir = Find(infos, "a_directory");
    const auto* file = Find(infos, "a_file");
    REQUIRE(dir);
    REQUIRE(file);
    REQUIRE(dir->type == FileInfo::Type::kDirectory);
    REQUIRE(dir->total_size == 0);
    REQUIRE(file->type == FileInfo::Type::kFile);
    REQUIRE(file->total_size == 4);
  }

#if !XE_PLATFORM_WIN32
  SECTION("a symlinked directory is a directory") {
    // dirent::d_type reports DT_LNK here, so classifying from it made a
    // symlinked directory look like a file.
    std::filesystem::create_directory_symlink(
        scratch.path() / "a_directory", scratch.path() / "linked_directory",
        ec);
    REQUIRE(!ec);
    auto infos = xe::filesystem::ListFiles(scratch.path());
    const auto* link = Find(infos, "linked_directory");
    REQUIRE(link);
    REQUIRE(link->type == FileInfo::Type::kDirectory);
  }

  SECTION("a dangling symlink reports the link, not a garbage size") {
    // stat fails on it, and its return used to be discarded, leaving the
    // struct indeterminate and feeding the size and the timestamps from it.
    // The lstat fallback describes the link itself, whose size is the length
    // of the path it holds.
    const auto target = scratch.path() / "not_here";
    std::filesystem::create_symlink(target, scratch.path() / "dangling", ec);
    REQUIRE(!ec);
    auto infos = xe::filesystem::ListFiles(scratch.path());
    const auto* dangling = Find(infos, "dangling");
    REQUIRE(dangling);
    REQUIRE(dangling->type == FileInfo::Type::kFile);
    REQUIRE(dangling->total_size == target.string().size());
  }
#endif  // !XE_PLATFORM_WIN32
}

#if XE_PLATFORM_LINUX
TEST_CASE("Executable folder of an AppImage", "[filesystem]") {
  const auto executable_folder =
      xe::filesystem::GetExecutablePath().parent_path();
  const auto appdir = executable_folder.parent_path();

  SECTION("not an AppImage gives the executable folder") {
    ScopedEnv appdir_env("APPDIR", nullptr);
    ScopedEnv appimage_env("APPIMAGE", nullptr);
    REQUIRE(xe::filesystem::GetExecutableFolder() == executable_folder);
  }

  SECTION("a mounted AppImage gives the folder of the .AppImage") {
    ScopedEnv appdir_env("APPDIR", appdir.c_str());
    ScopedEnv appimage_env("APPIMAGE",
                           "/home/user/games/xenia_canary.AppImage");
    REQUIRE(xe::filesystem::GetExecutableFolder() == "/home/user/games");
  }

  SECTION("an extracted AppImage gives squashfs-root") {
    ScopedEnv appdir_env("APPDIR", appdir.c_str());
    ScopedEnv appimage_env("APPIMAGE", nullptr);
    REQUIRE(xe::filesystem::GetExecutableFolder() == appdir);
  }

  SECTION("a trailing slash on APPDIR is ignored") {
    const std::string appdir_slash = appdir.string() + "/";
    ScopedEnv appdir_env("APPDIR", appdir_slash.c_str());
    ScopedEnv appimage_env("APPIMAGE", nullptr);
    REQUIRE(xe::filesystem::GetExecutableFolder() == appdir);
  }

  SECTION("variables inherited from another AppImage are ignored") {
    ScopedEnv appdir_env("APPDIR", "/tmp/.mount_SomeOtherApp");
    ScopedEnv appimage_env("APPIMAGE", "/home/user/other.AppImage");
    REQUIRE(xe::filesystem::GetExecutableFolder() == executable_folder);
  }

  SECTION("a relative APPDIR is ignored") {
    ScopedEnv appdir_env("APPDIR", "squashfs-root");
    ScopedEnv appimage_env("APPIMAGE", nullptr);
    REQUIRE(xe::filesystem::GetExecutableFolder() == executable_folder);
  }
}
#endif  // XE_PLATFORM_LINUX

}  // namespace xe::base::test
