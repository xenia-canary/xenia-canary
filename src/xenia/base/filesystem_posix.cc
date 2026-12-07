/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2022 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/base/assert.h"
#include "xenia/base/filesystem.h"
#include "xenia/base/logging.h"
#include "xenia/base/string.h"
#include "xenia/xbox.h"

#include <assert.h>
#include <dirent.h>
#include <fcntl.h>
#include <ftw.h>
#include <pwd.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <cstdlib>
#include <cstring>
#if XE_PLATFORM_MAC
#include <limits.h>
#include <mach-o/dyld.h>
#endif

namespace xe {

std::string path_to_utf8(const std::filesystem::path& path) {
  return path.string();
}

std::u16string path_to_utf16(const std::filesystem::path& path) {
  return xe::to_utf16(path.string());
}

std::filesystem::path to_path(const std::string_view source) { return source; }

std::filesystem::path to_path(const std::u16string_view source) {
  return xe::to_utf8(source);
}

namespace filesystem {

std::filesystem::path GetExecutablePath() {
#if XE_PLATFORM_MAC
  char path[PATH_MAX];
  uint32_t size = sizeof(path);
  if (_NSGetExecutablePath(path, &size) == 0) {
    char real_path[PATH_MAX];
    if (realpath(path, real_path)) {
      return std::string(real_path);
    }
    return std::string(path);
  }
  return std::string();
#else
  char buff[FILENAME_MAX] = "";
  ssize_t len = readlink("/proc/self/exe", buff, sizeof(buff) - 1);
  if (len != -1) {
    buff[len] = '\0';
    return std::string(buff);
  }
  return std::string();
#endif
}

std::filesystem::path GetExecutableFolder() {
  const std::filesystem::path executable_folder =
      GetExecutablePath().parent_path();

#if !XE_PLATFORM_MAC
  // A child process inherits APPDIR, so it must also hold the executable.
  const char* appdir_env = std::getenv("APPDIR");

  if (appdir_env && appdir_env[0] == '/') {
    std::filesystem::path appdir =
        std::filesystem::path(appdir_env).lexically_normal();

    if (!appdir.has_filename()) {
      appdir = appdir.parent_path();
    }

    const std::filesystem::path relative =
        executable_folder.lexically_relative(appdir);

    if (!relative.empty() && *relative.begin() != "..") {
      const char* appimage = std::getenv("APPIMAGE");

      if (appimage && appimage[0] == '/') {
        return std::filesystem::path(appimage).parent_path();
      }

      return appdir;
    }
  }
#endif

  return executable_folder;
}

std::filesystem::path GetUserFolder() {
  // get preferred data home
  char* home = std::getenv("XDG_DATA_HOME");
  if (home) {
    return std::string(home);
  }

  // if XDG_DATA_HOME not set, fallback to HOME directory
  home = std::getenv("HOME");

  // if HOME not set, fall back to this
  if (home == NULL) {
    struct passwd pw1;
    struct passwd* pw;
    char buf[4096];  // could potentionally lower this
    getpwuid_r(getuid(), &pw1, buf, sizeof(buf), &pw);
    assert(&pw1 == pw);  // sanity check
    home = pw->pw_dir;
  }

  return std::filesystem::path(home) / ".local" / "share";
}

std::filesystem::path GetStateFolder() {
  char* state_home = std::getenv("XDG_STATE_HOME");
  if (state_home && state_home[0]) {
    return std::string(state_home);
  }
  char* home = std::getenv("HOME");
  if (!home) {
    struct passwd pw1;
    struct passwd* pw;
    char buf[4096];
    getpwuid_r(getuid(), &pw1, buf, sizeof(buf), &pw);
    assert(&pw1 == pw);
    home = pw->pw_dir;
  }
  return std::filesystem::path(home) / ".local" / "state";
}

FILE* OpenFile(const std::filesystem::path& path, const std::string_view mode) {
  return fopen(path.c_str(), std::string(mode).c_str());
}

bool Seek(FILE* file, int64_t offset, int origin) {
  return fseeko(file, offset, origin) == 0;
}

int64_t Tell(FILE* file) { return int64_t(ftello(file)); }

bool TruncateStdioFile(FILE* file, uint64_t length) {
  if (fflush(file)) {
    return false;
  }
  int64_t position = Tell(file);
  if (position < 0) {
    return false;
  }
  if (ftruncate(fileno(file), length)) {
    return false;
  }
  if (uint64_t(position) > length) {
    if (!Seek(file, 0, SEEK_END)) {
      return false;
    }
  }
  return true;
}

static uint64_t convertUnixtimeToWinFiletime(time_t unixtime) {
  // Unix uses seconds since 1/1/1970, Windows uses 100ns intervals since
  // 1/1/1601. Convert and add the epoch difference.
  // See https://msdn.microsoft.com/en-us/library/ms724228
  uint64_t filetime = (uint64_t(unixtime) * 10000000) + 116444736000000000ULL;
  return filetime;
}

bool CreateEmptyFile(const std::filesystem::path& path) {
  int file = creat(path.c_str(), 0774);
  if (file >= 0) {
    close(file);
    return true;
  }
  return false;
}

class PosixFileHandle : public FileHandle {
 public:
  PosixFileHandle(std::filesystem::path path, int handle, bool append_only)
      : FileHandle(std::move(path)),
        handle_(handle),
        append_only_(append_only) {}
  ~PosixFileHandle() override {
    close(handle_);
    handle_ = -1;
  }
  bool Read(size_t file_offset, void* buffer, size_t buffer_length,
            size_t* out_bytes_read) override {
    ssize_t out = pread(handle_, buffer, buffer_length, file_offset);
    if (out >= 0) {
      *out_bytes_read = out;
      return true;
    } else {
      *out_bytes_read = 0;
      return false;
    }
  }
  bool Write(size_t file_offset, const void* buffer, size_t buffer_length,
             size_t* out_bytes_written) override {
    // Linux pwrite(2) ignores the offset on an O_APPEND descriptor and
    // appends instead, so an append-only handle has to use write().
    ssize_t out = append_only_
                      ? write(handle_, buffer, buffer_length)
                      : pwrite(handle_, buffer, buffer_length, file_offset);
    if (out >= 0) {
      *out_bytes_written = out;
      return true;
    } else {
      *out_bytes_written = 0;
      return false;
    }
  }
  bool SetLength(size_t length) override {
    return ftruncate(handle_, length) >= 0 ? true : false;
  }
  void Flush() override { fsync(handle_); }

 private:
  int handle_ = -1;
  bool append_only_ = false;
};

std::unique_ptr<FileHandle> FileHandle::OpenExisting(
    const std::filesystem::path& path, uint32_t desired_access) {
  int open_access = 0;
  if (desired_access & FileAccess::kGenericRead) {
    open_access |= O_RDONLY;
  }
  if (desired_access & FileAccess::kGenericWrite) {
    open_access |= O_WRONLY;
  }
  if (desired_access & FileAccess::kGenericExecute) {
    // Unsupported
  }
  if (desired_access & FileAccess::kFileReadData) {
    open_access |= O_RDONLY;
  }
  // Append counts as a write right: an append-only handle still has to be
  // opened writable, or every write to it fails.
  if (desired_access &
      (FileAccess::kFileWriteData | FileAccess::kFileAppendData)) {
    open_access |= O_WRONLY;
  }
  if (desired_access & FileAccess::kGenericRead &&
      desired_access & FileAccess::kGenericWrite) {
    open_access = O_RDWR;
  }
  if (desired_access & FileAccess::kFileReadData &&
      desired_access &
          (FileAccess::kFileWriteData | FileAccess::kFileAppendData)) {
    open_access = O_RDWR;
  }
  if (desired_access & FileAccess::kGenericAll) {
    open_access = O_RDWR;
  }
  // O_APPEND only when append is the sole write right, matching Win32 where
  // FILE_APPEND_DATA without FILE_WRITE_DATA is what makes a handle
  // append-only. Linux pwrite(2) ignores the offset on an O_APPEND
  // descriptor, so setting it for a handle that also writes normally sends
  // every positioned write to the end of the file.
  const bool append_only = (desired_access & FileAccess::kFileAppendData) &&
                           !(desired_access & (FileAccess::kGenericWrite |
                                               FileAccess::kFileWriteData |
                                               FileAccess::kGenericAll));
  if (append_only) {
    open_access |= O_APPEND;
  }
  int handle = open(path.c_str(), open_access);
  if (handle == -1) {
    // TODO(benvanik): pick correct response.
    return nullptr;
  }
  return std::make_unique<PosixFileHandle>(path, handle, append_only);
}

std::optional<FileInfo> GetInfo(const std::filesystem::path& path) {
  FileInfo info{};
  struct stat st;
  if (stat(path.c_str(), &st) == 0) {
    if (S_ISDIR(st.st_mode)) {
      info.type = FileInfo::Type::kDirectory;
      // On Linux st.st_size can have non-zero size (generally 4096) so make 0
      info.total_size = 0;
    } else {
      info.type = FileInfo::Type::kFile;
      info.total_size = st.st_size;
    }
    info.path = path.parent_path();
    info.name = path.filename();
    info.create_timestamp = convertUnixtimeToWinFiletime(st.st_ctime);
    info.access_timestamp = convertUnixtimeToWinFiletime(st.st_atime);
    info.write_timestamp = convertUnixtimeToWinFiletime(st.st_mtime);
    return std::move(info);
  }
  return {};
}

std::vector<FileInfo> ListFiles(const std::filesystem::path& path) {
  std::vector<FileInfo> result;

  DIR* dir = opendir(path.c_str());
  if (!dir) {
    return result;
  }

  while (auto ent = readdir(dir)) {
    if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
      continue;
    }

    FileInfo info;

    info.name = ent->d_name;
    const auto child_path = path / info.name;
    struct stat st;
    // A failed stat leaves the struct indeterminate, and it fed the
    // timestamps and the size: a dangling symlink, an entry deleted between
    // the readdir and the stat, or EACCES on a path component.
    if (stat(child_path.c_str(), &st) != 0 &&
        lstat(child_path.c_str(), &st) != 0) {
      std::memset(&st, 0, sizeof(st));
    }
    info.create_timestamp = convertUnixtimeToWinFiletime(st.st_ctime);
    info.access_timestamp = convertUnixtimeToWinFiletime(st.st_atime);
    info.write_timestamp = convertUnixtimeToWinFiletime(st.st_mtime);
    info.path = path;
    // d_type is unreliable: DT_LNK for a symlinked directory, and DT_UNKNOWN
    // on filesystems that do not fill it in, which includes many FUSE and
    // network mounts and some XFS configurations. Classify from the stat.
    if (S_ISDIR(st.st_mode)) {
      info.type = FileInfo::Type::kDirectory;
      info.total_size = 0;
    } else {
      info.type = FileInfo::Type::kFile;
      info.total_size = st.st_size;
    }
    result.push_back(info);
  }
  closedir(dir);
  return std::move(result);
}

bool SetAttributes(const std::filesystem::path& path, uint64_t attributes) {
  struct stat st;
  if (stat(path.c_str(), &st) != 0) {
    return false;
  }
  mode_t mode = st.st_mode;
  if (attributes & X_FILE_ATTRIBUTE_READONLY) {
    mode &= ~(S_IWUSR | S_IWGRP | S_IWOTH);
  } else {
    mode |= S_IWUSR;
  }
  return chmod(path.c_str(), mode) == 0;
}

}  // namespace filesystem
}  // namespace xe
