#!/usr/bin/env python3

# Copyright 2025 Ben Vanik. All Rights Reserved.

"""Main build script and tooling for xenia.

Run with --help or no arguments for possible commands.
"""
from datetime import datetime
from multiprocessing import Pool
from concurrent.futures import ThreadPoolExecutor, as_completed
from functools import partial
from argparse import ArgumentParser, ArgumentTypeError
from glob import glob
from json import dump as jsondump, load as jsonload, loads as jsonloads
import os
from re import findall as re_findall
from re import fullmatch as re_fullmatch
import platform
from shutil import rmtree, which
import subprocess
import sys
import stat
from time import monotonic
from xml.etree import ElementTree
import enum

__author__ = "ben.vanik@gmail.com (Ben Vanik)"


self_path = os.path.dirname(os.path.abspath(__file__))

# TODO: Automate getting these entries
XENIA_TARGETS = [
    "aes_128",
    "capstone",
    "dxbc",
    "discord-rpc",
    "fmt",
    "glslang-spirv",
    "imgui",
    "libavcodec",
    "libavformat",
    "libavutil",
    "mspack",
    "pugixml",
    "snappy",
    "xxhash",
    "zarchive",
    "zlib-ng",
    "zstd",
    "xenia-app",
    "xenia-app-discord",
    "xenia-apu",
    "xenia-apu-nop",
    "xenia-apu-sdl",
    "xenia-base",
    "xenia-core",
    "xenia-cpu",
    "xenia-cpu-backend-x64",
    "xenia-debug-ui",
    "xenia-gpu",
    "xenia-gpu-null",
    "xenia-gpu-vulkan",
    "xenia-gpu-vulkan-spirv-shaders",
    "xenia-helper-sdl",
    "xenia-hid",
    "xenia-hid-nop",
    "xenia-hid-sdl",
    "xenia-hid-skylander",
    "xenia-kernel",
    "xenia-patcher",
    "xenia-ui",
    "xenia-ui-vulkan",
    "xenia-ui-vulkan-spirv-shaders",
    "xenia-vfs",
]

class bcolors:
#    HEADER = "\033[95m"
#    OKBLUE = "\033[94m"
    OKCYAN = "\033[96m"
#    OKGREEN = "\033[92m"
    WARNING = "\033[93m"
    FAIL = "\033[91m"
    ENDC = "\033[0m"
#    BOLD = "\033[1m"
#    UNDERLINE = "\033[4m"

def print_error(text: str):
    print(f"{bcolors.FAIL}ERROR: {text}{bcolors.ENDC}")

def print_warning(text: str):
    print(f"{bcolors.WARNING}WARNING: {text}{bcolors.ENDC}")

class ResultStatus(enum.Enum):
    SUCCESS = enum.auto()
    FAILURE = enum.auto()

def print_status(status: ResultStatus):
    if status == ResultStatus.SUCCESS:
        print(f"{bcolors.OKCYAN}Success!{bcolors.ENDC}")
    elif status == ResultStatus.FAILURE:
        print(f"{bcolors.FAIL}Error!{bcolors.ENDC}")


# Detect if building on Android via Termux.
host_linux_platform_is_android = False
if sys.platform == "linux":
    try:
        host_linux_platform_is_android = subprocess.Popen(
            ["uname", "-o"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
            text=True).communicate()[0] == "Android\n"
    except Exception:
        pass


def import_subprocess_environment(args):
    popen = subprocess.Popen(
        args, shell=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    variables, _ = popen.communicate()

    envvars_to_save = (
        "DEVENVDIR",
        "INCLUDE",
        "LIB",
        "LIBPATH",
        "PATH",
        "PATHEXT",
        "SYSTEMROOT",
        "TEMP",
        "TMP",
        "VCINSTALLDIR",
        "WindowsSdkDir",
        "PROGRAMFILES",
        "ProgramFiles(x86)",
        "VULKAN_SDK"
        "CC",
        "CXX",
        )

    # Extract and parse environment variables from stdout
    for line in variables.splitlines():
        if line.find("=") != -1:
            for envvar in envvars_to_save:
                var, setting = line.split("=", 1)

                var = var.upper()
                envvar = envvar.upper()

                if envvar == var:
                    if envvar == "PATH":
                        setting = f"{os.path.dirname(sys.executable)}{os.pathsep}{setting}"

                    os.environ[var] = setting
                    break

VSVERSION_MINIMUM = 2022
VS_GENERATOR_MAP = {
    2022: "Visual Studio 17 2022",
    2026: "Visual Studio 18 2026",
}


def get_vs_generator(vs_path, product_line_version, platform_type):
    """Returns the CMake Visual Studio generator and optional platform toolset.

    For newer VS versions, use the latest generator in the table with the newest
    toolset found in the installation.
    """
    vs_generator = VS_GENERATOR_MAP.get(product_line_version)
    if vs_generator:
        return vs_generator, None
    latest_known = max(VS_GENERATOR_MAP.keys())
    vs_generator = VS_GENERATOR_MAP[latest_known]
    print(f"  Note: VS {product_line_version} detected.")
    print(f"  Using \"{vs_generator}\" generator with that instance.")
    toolset = None
    vc_dir = os.path.join(vs_path or "", "MSBuild", "Microsoft", "VC")
    if os.path.isdir(vc_dir):
        # Newest VC targets folder (e.g. v180)
        vc_versions = sorted(
            (d for d in os.listdir(vc_dir) if re_fullmatch(r"v\d+", d)),
            key=lambda d: int(d[1:]))
        for vc_version in reversed(vc_versions):
            toolsets_dir = os.path.join(
                vc_dir, vc_version, "Platforms", platform_type, "PlatformToolsets")
            if not os.path.isdir(toolsets_dir):
                continue
            toolsets = sorted(
                (d for d in os.listdir(toolsets_dir) if re_fullmatch(r"v\d+", d)),
                key=lambda d: int(d[1:]))
            if toolsets:
                toolset = toolsets[-1]
                break
    print(f"  Using \"{toolset}\" toolset.")
    return vs_generator, toolset


def import_vs_environment():
    """Finds the installed Visual Studio version and imports
    interesting environment variables into os.environ.

    Returns:
      A version such as 2022 or None if no installation is found.
    """

    if sys.platform != "win32":
        return None

    version = None
    install_path = None
    env_tool_args = None

    # Backslashes, so Windows finds it in the working directory even with
    # NoDefaultCurrentDirectoryInExePath set
    vswhere = subprocess.check_output(
        "tools\\vswhere\\vswhere.exe -version \"[17,)\" -latest -prerelease -format json -utf8 -products"
        " Microsoft.VisualStudio.Product.Enterprise"
        " Microsoft.VisualStudio.Product.Professional"
        " Microsoft.VisualStudio.Product.Community"
        " Microsoft.VisualStudio.Product.BuildTools",
        encoding="utf-8",
    )
    if vswhere:
        vswhere = jsonloads(vswhere)
    if vswhere and len(vswhere) > 0:
        version = int(vswhere[0].get("catalog", {}).get("productLineVersion", VSVERSION_MINIMUM))
        install_path = vswhere[0].get("installationPath", None)

    if not version or not install_path:
        return None

    vsdevcmd_path = os.path.join(install_path, "Common7", "Tools", "VsDevCmd.bat")
    if os.access(vsdevcmd_path, os.X_OK):
        env_tool_args = [vsdevcmd_path, "-arch=amd64", "-host_arch=amd64", "&&", "set"]
    else:
        vcvars_path = os.path.join(install_path, "VC", "Auxiliary", "Build", "vcvarsall.bat")
        env_tool_args = [vcvars_path, "x64", "&&", "set"]

    # VsDevCmd launches PowerShell to send telemetry unless told not to.
    os.environ["VSCMD_SKIP_SENDTELEMETRY"] = "1"
    import_subprocess_environment(env_tool_args)
    os.environ["VSVERSION"] = f"{version}"
    return version


vs_version = import_vs_environment()

default_branch = "canary_experimental"

def setup_vulkan_sdk():
    """Setup Vulkan SDK environment variables if not already set.

    Returns:
        True if Vulkan SDK is available and valid, False otherwise.
    """
    # Check if VULKAN_SDK is already set and valid
    existing_vulkan_sdk = os.environ.get("VULKAN_SDK")
    if existing_vulkan_sdk:
        if os.path.exists(existing_vulkan_sdk):
            if has_bin("spirv-opt"):
                print(f"VULKAN_SDK is set to {existing_vulkan_sdk}")
                return True
            print_warning(f"VULKAN_SDK is set to {existing_vulkan_sdk} but spirv-opt not found in PATH")
        else:
            print_warning(f"VULKAN_SDK is set to {existing_vulkan_sdk} but directory does not exist")
        return False

    if sys.platform != "win32":
        # On Linux, find spirv-opt in PATH and set VULKAN_SDK based on its location
        spirv_opt_path = get_bin("spirv-opt")
        if spirv_opt_path:
            # spirv-opt is typically in $VULKAN_SDK/bin/, so get parent directory
            spirv_bin_dir = os.path.dirname(spirv_opt_path)
            vulkan_sdk = os.path.dirname(spirv_bin_dir)
            os.environ["VULKAN_SDK"] = vulkan_sdk
            print(f"Found Vulkan SDK at {vulkan_sdk} (from spirv-opt location)")
            return True
        return False

    # Windows: Check if Vulkan SDK is installed at the default location
    vulkan_base = "C:\\VulkanSDK"
    if not os.path.exists(vulkan_base):
        return False

    try:
        subdirs = [d for d in os.listdir(vulkan_base)
                   if os.path.isdir(os.path.join(vulkan_base, d))]
        if not subdirs:
            return False

        vulkan_sdk = os.path.join(vulkan_base, subdirs[0])
        vulkan_bin = os.path.join(vulkan_sdk, "Bin")

        os.environ["VULKAN_SDK"] = vulkan_sdk
        os.environ["PATH"] = f"{vulkan_bin}{os.pathsep}{os.environ['PATH']}"

        print(f"Found Vulkan SDK at {vulkan_sdk}")
        return True
    except Exception:
        return False


def get_dir_newest_mtime(directory):
    """Get the newest modification time in a directory tree (files and dirs).

    Checks both files and directories to catch deletions/additions.
    """
    newest = 0
    try:
        for root, dirs, files in os.walk(directory):
            # Skip bytecode subdirectories when scanning source
            dirs[:] = [d for d in dirs if d != "bytecode"]
            # Check directory mtime (changes when files added/removed)
            mtime = os.path.getmtime(root)
            if mtime > newest:
                newest = mtime
            for name in files:
                mtime = os.path.getmtime(os.path.join(root, name))
                if mtime > newest:
                    newest = mtime
    except OSError:
        pass
    return newest


def get_dir_oldest_mtime(directory):
    """Get the oldest modification time in a directory tree (files and dirs).

    Checks both files and directories to catch deletions/additions.
    """
    oldest = float('inf')
    try:
        for root, dirs, files in os.walk(directory):
            # Check directory mtime
            mtime = os.path.getmtime(root)
            if mtime < oldest:
                oldest = mtime
            for name in files:
                mtime = os.path.getmtime(os.path.join(root, name))
                if mtime < oldest:
                    oldest = mtime
    except OSError:
        pass
    return oldest



def main():
    # Add self to the root search path.
    sys.path.insert(0, self_path)

    # Setup Vulkan SDK and check if available
    setup_vulkan_sdk()

    # Augment path to include our fancy things.
    os.environ["PATH"] += os.pathsep + os.pathsep.join([
        self_path,
        os.path.abspath(os.path.join("tools", "build")),
        ])

    # Check git exists.
    if not has_bin("git"):
        print_warning("Git should be installed and on PATH. Version info will be omitted from all binaries!\n")
    elif not git_is_repository():
        print_warning("The source tree is unversioned. Version info will be omitted from all binaries!\n")

    # Check python version.
    python_minimum_ver = 3,6
    if not sys.version_info[:2] >= (python_minimum_ver[0], python_minimum_ver[1]) or not sys.maxsize > 2**32:
        print_error(f"Python {python_minimum_ver[0]}.{python_minimum_ver[1]}+ 64-bit must be installed and on PATH")
        sys.exit(1)

    # Grab Visual Studio version and execute shell to set up environment.
    if sys.platform == "win32" and not vs_version:
        print_warning("Visual Studio not found!"
              "\nBuilding for Windows will not be supported."
              " Please refer to the building guide:"
              f"\nhttps://github.com/xenia-canary/xenia-canary/blob/{default_branch}/docs/building.md")

    # Setup main argument parser and common arguments.
    parser = ArgumentParser(prog="xenia-build.py")

    # Grab all commands and populate the argument parser for each.
    subparsers = parser.add_subparsers(title="subcommands",
                                       dest="subcommand")
    commands = discover_commands(subparsers)

    # If the user passed no args, die nicely.
    if len(sys.argv) == 1:
        parser.print_help()
        sys.exit(1)

    # Gather any arguments that we want to pass to child processes.
    command_args = sys.argv[1:]
    pass_args = []
    try:
        pass_index = command_args.index("--")
        pass_args = command_args[pass_index + 1:]
        command_args = command_args[:pass_index]
    except Exception:
        pass

    # Parse command name and dispatch.
    args = vars(parser.parse_args(command_args))
    command_name = args["subcommand"]
    try:
        command = commands[command_name]
        return_code = command.execute(args, pass_args, os.getcwd())
    except Exception:
        raise
    sys.exit(return_code)


def print_box(msg):
    """Prints an important message inside a box
    """
    print(
        "┌{0:─^{2}}╖\n"
        "│{1: ^{2}}║\n"
        "╘{0:═^{2}}╝\n"
        .format("", msg, len(msg) + 2))


def has_bin(binary):
    """Checks whether the given binary is present.

    Args:
      binary: binary name (without .exe, etc).

    Returns:
      True if the binary exists.
    """
    bin_path = get_bin(binary)
    if not bin_path:
        return False
    return True


def get_bin(binary):
    """Checks whether the given binary is present and returns the path.

    Args:
      binary: binary name (without .exe, etc).

    Returns:
      Full path to the binary or None if not found.
    """
    for path in os.environ["PATH"].split(os.pathsep):
        path = path.strip("\"")
        exe_file = os.path.join(path, binary)
        if os.path.isfile(exe_file) and os.access(exe_file, os.X_OK):
            return exe_file
        exe_file += ".exe"
        if os.path.isfile(exe_file) and os.access(exe_file, os.X_OK):
            return exe_file
    return None


def shell_call(command, throw_on_error=True, stdout_path=None, stderr_path=None, shell=False):
    """Executes a shell command.

    Args:
      command: Command to execute, as a list of parameters.
      throw_on_error: Whether to throw an error or return the status code.
      stdout_path: File path to write stdout output to.
      stderr_path: File path to write stderr output to.

    Returns:
      If throw_on_error is False the status code of the call will be returned.
    """
    stdout_file = None
    if stdout_path:
        stdout_file = open(stdout_path, "w")
    stderr_file = None
    if stderr_path:
        stderr_file = open(stderr_path, "w")
    result = 0
    try:
        if throw_on_error:
            result = 1
            subprocess.check_call(command, shell=shell, stdout=stdout_file, stderr=stderr_file)
            result = 0
        else:
            result = subprocess.call(command, shell=shell, stdout=stdout_file, stderr=stderr_file)
    finally:
        if stdout_file:
            stdout_file.close()
        if stderr_file:
            stderr_file.close()
    return result


def generate_source_class(path):
    header_path = f"{path}.h"
    source_path = f"{path}.cc"

    if os.path.isfile(header_path) or os.path.isfile(source_path):
        print_error("Target file already exists")
        return 1

    if generate_source_file(header_path) > 0:
        return 1
    if generate_source_file(source_path) > 0:
        # remove header if source file generation failed
        os.remove(os.path.join(source_root, header_path))
        return 1

    return 0

def generate_source_file(path):
    """Generates a source file at the specified path containing copyright notice
    """
    copyright = f"""/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright {datetime.now().year} Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */"""

    if os.path.isfile(path):
        print_error("Target file already exists")
        return 1
    try:
        with open(path, "w") as f:
            f.write(copyright)
    except Exception as e:
        print_error(f"Could not write to file [path {path}]")
        return 1

    return 0



def git_is_repository():
    """Checks if git is available and this source tree is versioned.
    """
    if not has_bin("git"):
        return False
    return shell_call([
        "git",
        "rev-parse",
        "--is-inside-work-tree",
        ], throw_on_error=False, stdout_path=os.devnull, stderr_path=os.devnull) == 0

def git_submodules_up_to_date(submodules):
    """Checks whether the submodules are checked out at their recorded commits.

    Reads each submodule's HEAD file directly, because git spawns a process per
    submodule for sync, update and status, which takes seconds on Windows.

    Args:
      submodules: Submodule paths to check, or an empty list for all of them.

    Returns:
      True if nothing needs updating. False if anything is missing, differs,
      or could not be determined.
    """
    try:
        index = subprocess.check_output(["git", "ls-files", "-s"], text=True)
        for line in index.splitlines():
            if not line.startswith("160000 "):
                continue
            info, path = line.split("\t", 1)
            if submodules and path not in submodules:
                continue
            git_dir = os.path.join(path, ".git")
            if os.path.isfile(git_dir):
                with open(git_dir) as f:
                    pointer = f.read().strip()
                if not pointer.startswith("gitdir: "):
                    return False
                git_dir = os.path.join(path, pointer[len("gitdir: "):])
            with open(os.path.join(git_dir, "HEAD")) as f:
                head = f.read().strip()
            # A HEAD on a branch reads as "ref: ...", which also returns False.
            if head != info.split()[1]:
                return False
        return True
    except (OSError, subprocess.CalledProcessError):
        return False


def git_submodule_update():
    """Runs a git submodule sync, init, and update.
    """
    if sys.platform == "linux":
        submodules_ignore = ["DirectX-Headers", "DirectXShaderCompiler"]
    else:
        submodules_ignore = []
    if is_amd64():
        submodules_ignore.append("xbyak_aarch64")
    if submodules_ignore:
        with open(".gitmodules") as f:
            gitmodules = f.read()
        submodules = re_findall(r"(?<=path = )(?!third_party\/(?:" + "|".join(submodules_ignore) + r")).+", gitmodules)
    else:
        submodules = []
    if git_submodules_up_to_date(submodules):
        print("  submodules already up to date")
        return
    # Sync submodule URLs from .gitmodules to local config
    shell_call([
        "git",
        "submodule",
        "sync",
        *submodules,
        ])
    # Then update all submodules to their recorded commits
    shell_call([
        "git",
        "-c",
        "fetch.recurseSubmodules=on-demand",
        "submodule",
        "update",
        "--init",
        "--depth=1",
        "-j", f"{os.cpu_count()}",
        *submodules,
        ])


# LLVM major version the Linux build uses, the same as CI (see
# .github/workflows/Orchestrator.yml).
LINUX_LLVM_VERSION = 20

# Packages needed to build xenia on Linux, per package manager. Keep in sync
# with docs/building.md.
LINUX_DEPENDENCIES = {
    "apt-get": [
        "build-essential", "pkg-config", "cmake", "ninja-build",
        "libc++-dev", "libc++abi-dev", "libgtk-3-dev", "liblz4-dev",
        "qt6-base-dev",
        "libudev-dev", "libasound2-dev", "libpulse-dev", "libpipewire-0.3-dev",
        "libvulkan-dev", "libx11-xcb-dev", "libxcb1-dev", "libfontconfig-dev",
        "mesa-vulkan-drivers", "spirv-tools", "glslang-tools",
    ],
    "dnf": [
        "gcc-c++", "make", "pkgconf-pkg-config", "cmake", "ninja-build",
        "clang", "lld", "llvm", "compiler-rt", "clang-tools-extra",
        "libcxx-devel", "libcxxabi-devel", "gtk3-devel", "lz4-devel",
        "qt6-qtbase-devel",
        "systemd-devel", "alsa-lib-devel", "pulseaudio-libs-devel",
        "pipewire-devel", "vulkan-loader-devel", "libX11-devel",
        "libxcb-devel", "fontconfig-devel",
        "mesa-vulkan-drivers", "spirv-tools", "glslang",
    ],
    "pacman": [
        "base-devel", "pkgconf", "cmake", "ninja",
        "clang", "lld", "llvm", "compiler-rt",
        "libc++", "gtk3", "qt6-base", "lz4", "systemd-libs", "alsa-lib", "libpulse",
        "pipewire", "vulkan-icd-loader", "vulkan-headers", "libx11", "libxcb",
        "fontconfig", "spirv-tools", "glslang",
    ],
}

# apt-get installs LLVM as versioned packages so the build gets the same
# clang as CI whatever the distro's default is. dnf and pacman ship one
# current LLVM, which is in the lists above.
LINUX_APT_LLVM_PACKAGES = [
    f"clang-{LINUX_LLVM_VERSION}", f"lld-{LINUX_LLVM_VERSION}",
    f"llvm-{LINUX_LLVM_VERSION}", f"clang-tidy-{LINUX_LLVM_VERSION}",
]
LINUX_APT_LLVM_FALLBACK_PACKAGES = ["clang", "lld", "llvm", "clang-tidy"]

# Oldest SPIRV-Tools version that can compile the shaders, as (major, minor).
LINUX_MIN_SPIRV_TOOLS_VERSION = (2026, 1)


def is_linux_package_installed(package_manager, package):
    """Checks whether a system package is installed.

    Args:
      package_manager: Key of LINUX_DEPENDENCIES.
      package: Package name.

    Returns:
      True if the package is installed.
    """
    query = {
        "apt-get": ["dpkg-query", "-W", "-f=${Status}", package],
        "dnf": ["rpm", "-q", package],
        "pacman": ["pacman", "-Q", package],
    }[package_manager]

    result = subprocess.run(query, stdout=subprocess.PIPE,
                            stderr=subprocess.DEVNULL, text=True)
    if result.returncode != 0:
        return False

    # dpkg also knows about packages that were removed but not purged.
    if package_manager == "apt-get":
        return result.stdout.strip() == "install ok installed"

    return True


def get_tool_version(command):
    """Runs a --version style command and returns the first version number.

    Args:
      command: Command to run, as a list of parameters.

    Returns:
      A (major, minor) tuple, or None if the tool is missing or prints no
      version.
    """
    if not has_bin(command[0]):
        return None

    try:
        output = subprocess.run(command, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True).stdout
    except OSError:
        return None

    versions = re_findall(r"(\d+)\.(\d+)", output)
    if not versions:
        return None
    major, minor = versions[0]

    return int(major), int(minor)


def format_version(version):
    """Formats a (major, minor) tuple as "major.minor"."""
    return f"{version[0]}.{version[1]}"


def is_apt_package_available(package):
    """Checks whether apt can install a package from the configured sources.

    Args:
      package: Package name.

    Returns:
      True if apt has an installation candidate for the package.
    """
    result = subprocess.run(["apt-cache", "policy", package],
                            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                            text=True)
    if result.returncode != 0:
        return False
    candidates = re_findall(r"Candidate:\s*(\S+)", result.stdout)

    return bool(candidates) and candidates[0] != "(none)"


def get_linux_dependencies(package_manager, warn=True):
    """Returns the packages to install for a package manager.

    Args:
      package_manager: Key of LINUX_DEPENDENCIES.
      warn: Whether to warn when apt falls back to the default clang.

    Returns:
      A list of package names.
    """
    packages = list(LINUX_DEPENDENCIES[package_manager])
    if package_manager != "apt-get":
        return packages

    if all(is_apt_package_available(package)
           for package in LINUX_APT_LLVM_PACKAGES):
        return packages + LINUX_APT_LLVM_PACKAGES

    if warn:
        print_warning(
            f"clang-{LINUX_LLVM_VERSION} isn't available from your apt "
            f"sources, installing the distro's default clang instead. CI "
            f"builds with clang-{LINUX_LLVM_VERSION}, which you can get from "
            f"apt.llvm.org.")

    return packages + LINUX_APT_LLVM_FALLBACK_PACKAGES


def check_linux_tool_versions():
    """Warns when SPIRV-Tools is missing or too old to compile the shaders.
    """
    spirv_version = get_tool_version(["spirv-opt", "--version"])
    if not spirv_version:
        print_warning(
            "spirv-opt not found. Install the Vulkan SDK from LunarG and set "
            "VULKAN_SDK, see docs/building.md.")
    elif spirv_version < LINUX_MIN_SPIRV_TOOLS_VERSION:
        print_warning(
            f"spirv-opt {format_version(spirv_version)} is older than "
            f"{format_version(LINUX_MIN_SPIRV_TOOLS_VERSION)} and can't "
            f"compile the shaders. Install the Vulkan SDK from LunarG and set "
            f"VULKAN_SDK, see docs/building.md.")


def get_missing_linux_dependencies(package_manager, warn=True):
    """Returns the build dependencies that aren't installed.

    Args:
      package_manager: Key of LINUX_DEPENDENCIES.
      warn: Passed on to get_linux_dependencies.

    Returns:
      A list of package names.
    """
    return [package
            for package in get_linux_dependencies(package_manager, warn)
            if not is_linux_package_installed(package_manager, package)]


def run_as_root(command):
    """Runs a command as root, through sudo unless already running as root.

    Args:
      command: Command to run, as a list of parameters.

    Returns:
      The command's exit code, or 1 if sudo is needed but missing.
    """
    if os.geteuid() != 0:
        if not has_bin("sudo"):
            print_error(
                "sudo not found. Install the missing packages as root, or run "
                "this as root.")
            return 1
        command = ["sudo", *command]

    return shell_call(command, throw_on_error=False)


def install_linux_dependencies():
    """Installs the system packages needed to build xenia on Linux.

    Picks apt-get, dnf or pacman, whichever is present, and installs only the
    packages that are missing, through sudo unless already running as root.

    Returns:
      0 on success or when there is nothing to do, non-zero on error.
    """
    if sys.platform != "linux" or host_linux_platform_is_android:
        return 0

    package_manager = next(
        (name for name in LINUX_DEPENDENCIES if has_bin(name)), None)
    if not package_manager:
        print_warning(
            "No supported package manager found (apt-get, dnf or pacman). "
            "Install the dependencies listed in docs/building.md by hand.")
        return 0

    # On apt the list may be picked again after refreshing the package lists
    # below, so only that second pick warns about the clang fallback.
    missing = get_missing_linux_dependencies(
        package_manager, warn=package_manager != "apt-get")

    # apt only knows what its package lists hold, which may be stale. Refresh
    # them before installing, and pick the packages again since
    # clang-<version> may only show up afterwards.
    if package_manager == "apt-get" and missing:
        print("  updating apt package lists")
        ret = run_as_root(["apt-get", "update"])
        if ret:
            print_error("Updating the apt package lists failed.")
            return ret
        missing = get_missing_linux_dependencies(package_manager)

    if not missing:
        print("  all dependencies already installed")
        check_linux_tool_versions()
        return 0

    print(f"  missing: {' '.join(missing)}")
    if package_manager == "pacman":
        command = ["pacman", "-S", "--needed", *missing]
    else:
        command = [package_manager, "install", *missing]

    ret = run_as_root(command)
    if ret:
        print_error("Installing dependencies failed.")
        return ret

    check_linux_tool_versions()

    return 0


def get_linux_compilers(cc=None):
    """Picks the C and C++ compilers for a non-Windows build.

    Args:
      cc: Toolchain from --cc ("clang" or "gcc"), or None.

    Returns:
      A (c_compiler, cxx_compiler) tuple. CC and CXX win when set, then
      clang-<LINUX_LLVM_VERSION> when installed, then plain clang.
    """
    if cc == "gcc":
        return "gcc", "g++"

    if not cc and os.environ.get("CC"):
        c_compiler = os.environ["CC"]
        cxx_compiler = os.environ.get("CXX")
        if cxx_compiler:
            return c_compiler, cxx_compiler
        if "gcc" in c_compiler:
            return c_compiler, "g++"
        if "clang" in c_compiler:
            return c_compiler, c_compiler.replace("clang", "clang++", 1)
        return c_compiler, "clang++"

    versioned_c = f"clang-{LINUX_LLVM_VERSION}"
    versioned_cxx = f"clang++-{LINUX_LLVM_VERSION}"
    if has_bin(versioned_c) and has_bin(versioned_cxx):
        return versioned_c, versioned_cxx

    return "clang", "clang++"


def get_clang_format_binary():
    """Finds a clang-format binary. Aborts if none is found.

    Prefers the LLVM version CI lints with, as other versions may format code
    differently. Otherwise falls back to the newest one with a warning.

    Returns:
      A path to the clang-format executable.
    """
    clang_format_version_min = 19

    preferred_binary = f"clang-format-{LINUX_LLVM_VERSION}"
    if has_bin(preferred_binary):
        try:
            print(subprocess.check_output([preferred_binary, "--version"],
                                          text=True))
            return preferred_binary
        except (OSError, subprocess.CalledProcessError):
            pass

    # Build list of all potential clang-format binaries
    all_binaries = []

    # Check versioned binaries from 21 down to min, preferring newer
    for version in range(21, clang_format_version_min - 1, -1):
        binary = f"clang-format-{version}"
        if has_bin(binary):
            all_binaries.append(binary)

    # Also check generic clang-format
    all_binaries.append("clang-format")

    # Add Windows-specific paths
    if sys.platform == "win32":
        if "VCINSTALLDIR" in os.environ:
            if is_amd64():
                all_binaries.append(os.path.join(os.environ["VCINSTALLDIR"], "Tools", "Llvm", "x64", "bin", "clang-format.exe"))
            elif is_arm():
                all_binaries.append(os.path.join(os.environ["VCINSTALLDIR"], "Tools", "Llvm", "arm64", "bin", "clang-format.exe"))

        all_binaries.append(os.path.join(os.environ["ProgramFiles"], "LLVM", "bin", "clang-format.exe"))

    # Use the version CI lints with, or else the highest version available
    best_binary = None
    best_version = 0

    for binary in all_binaries:
        if has_bin(binary):
            try:
                clang_format_out = subprocess.check_output([binary, "--version"], text=True)
                version = int(clang_format_out.split("version ")[1].split(".")[0])
                if version == LINUX_LLVM_VERSION:
                    print(clang_format_out)
                    return binary
                if version >= clang_format_version_min and version > best_version:
                    best_version = version
                    best_binary = binary
                    best_output = clang_format_out
            except:
                continue

    if best_binary:
        print(best_output)
        print_warning(f"CI uses clang-format {LINUX_LLVM_VERSION}, version "
                      f"{best_version} may format code differently")
        return best_binary

    print_error(f"clang-format {clang_format_version_min} or newer is not on PATH")
    sys.exit(1)


def get_clang_tidy_binary():
    """Finds a clang-tidy binary.

    Returns:
      A path to the clang-tidy executable, or None if none is found.
    """
    for name in (f"clang-tidy-{LINUX_LLVM_VERSION}", "clang-tidy"):
        binary = get_bin(name)
        if binary:
            return binary
    if sys.platform == "win32":
        install_dirs = [os.path.join(os.environ["ProgramFiles"], "LLVM")]
        if "VCINSTALLDIR" in os.environ:
            llvm_arch = "arm64" if is_arm() else "x64"
            install_dirs.insert(0, os.path.join(
                os.environ["VCINSTALLDIR"], "Tools", "Llvm", llvm_arch))
        for install_dir in install_dirs:
            binary = os.path.join(install_dir, "bin", "clang-tidy.exe")
            if os.path.isfile(binary):
                return binary

    print_error("clang-tidy is not on PATH. On Linux, xb setup installs it.")

    return None


def write_single_config_compile_database(build_dir, config="Debug"):
    """Writes a copy of the compile database with one entry per source file.

    Ninja Multi-Config lists every file once per configuration, and clang-tidy
    checks every entry that matches a file, so each file would be checked
    once per configuration.

    Args:
      build_dir: Build directory holding compile_commands.json.
      config: Configuration whose entries to keep. Files without one keep
        their first entry.

    Returns:
      The directory holding the new compile_commands.json, or None if the
      build directory has no compile database.
    """
    source_path = os.path.join(build_dir, "compile_commands.json")
    if not os.path.isfile(source_path):
        return None

    with open(source_path, "r", encoding="utf-8") as f:
        entries = jsonload(f)

    config_dir = os.sep + config + os.sep
    by_file = {}
    for entry in entries:
        if (entry["file"] not in by_file or
                config_dir in os.path.normpath(entry.get("output", ""))):
            by_file[entry["file"]] = entry

    tidy_dir = os.path.join(build_dir, "tidy")
    os.makedirs(tidy_dir, exist_ok=True)
    with open(os.path.join(tidy_dir, "compile_commands.json"), "w",
              encoding="utf-8") as f:
        jsondump(list(by_file.values()), f, indent=2)

    return tidy_dir


def normalize_target_arch(value):
    """Normalizes --target-arch values to canonical names (arm64, x64, or None)."""
    v = value.lower()
    if v in ("arm64", "aarch64", "a64"):
        return "arm64"
    if v in ("x64", "x86_64", "amd64", "x86"):
        return "x64"
    raise ArgumentTypeError(
        f"unknown architecture '{value}' (expected: arm64, aarch64, a64, x64, amd64, x86_64, x86)")

def is_amd64():
    return normalize_target_arch(platform.machine()) in ("x64", "x86_64", "amd64", "x86")

def is_arm():
    return normalize_target_arch(platform.machine()) == "arm64"

def get_build_dir(target_arch=None):
    """Returns the Ninja build directory for the given target architecture.

    Uses a separate directory when cross-compiling to avoid cache conflicts.
    """
    is_native_arm64 = platform.machine() in ("ARM64", "aarch64")
    if target_arch == "arm64" and not is_native_arm64:
        return "build-arm64"
    if target_arch == "x64" and is_native_arm64:
        return "build-x64"
    return "build"


def run_cmake_configure(build_type="Release", cc=None, build_tests=False,
                        extra_args=None, target_arch=None):
    """Runs cmake configure on the project.

    Args:
      build_type: Build configuration (Debug, Release, Checked).
      cc: C compiler to use (e.g. 'clang', 'gcc').
      build_tests: If True, enables building test suites.
      extra_args: Additional arguments to pass to cmake (e.g. -D flags).
      target_arch: Target architecture override (e.g. 'arm64' for cross-compile).

    Returns:
      Return code from cmake.
    """
    # Cross-compilation via --target-arch is only supported on Windows where
    # we can locate the MSVC cross-compiler automatically.  On Linux it would
    # silently produce a native build in a differently-named directory.
    if target_arch is not None and sys.platform != "win32":
        is_native_arm64 = platform.machine() in ("ARM64", "aarch64")
        native_arch = "arm64" if is_native_arm64 else "x64"
        if target_arch != native_arch:
            print_error(
                f"Cross-compilation (--target-arch {target_arch}) is only "
                f"supported on Windows.\n"
                f"  The current host architecture is {native_arch}.")
            return 1

    build_dir = get_build_dir(target_arch)
    args = [
        "cmake",
        "-S", ".",
        "-B", build_dir,
        "-G", "Ninja Multi-Config",
    ]
    if sys.platform != "win32":
        c_compiler, cxx_compiler = get_linux_compilers(cc)
        args += [
            f"-DCMAKE_C_COMPILER={c_compiler}",
            f"-DCMAKE_CXX_COMPILER={cxx_compiler}",
        ]
    elif platform.machine() in ("ARM64", "aarch64") or target_arch == "arm64":
        # Determine the effective target and the appropriate compiler/environment.
        is_native_arm64 = platform.machine() in ("ARM64", "aarch64")
        if target_arch == "x64" and is_native_arm64:
            # Cross-compiling from ARM64 to x64
            target = "x64"
            vcvars_arg = "arm64_amd64"
            processor = "AMD64"
            cl_glob = r"C:\Program Files\Microsoft Visual Studio\*\*\VC\Tools\MSVC\*\bin\HostARM64\x64\cl.exe"
        else:
            # Targeting ARM64 (native or cross-compile from x64)
            target = "arm64"
            vcvars_arg = "x64_arm64"
            processor = "ARM64"
            cl_glob = r"C:\Program Files\Microsoft Visual Studio\*\*\VC\Tools\MSVC\*\bin\Hostx64\arm64\cl.exe"

        cl_paths = sorted(glob(cl_glob))
        if cl_paths:
            cl_exe = cl_paths[-1]
            # Derive the VS install root from the compiler path:
            # .../VC/Tools/MSVC/<ver>/bin/Host<x>/target<y>/cl.exe -> .../VC
            vc_root = cl_exe
            for _ in range(7):  # walk up 7 levels to VC/
                vc_root = os.path.dirname(vc_root)
            vcvarsall = os.path.join(vc_root, "Auxiliary", "Build", "vcvarsall.bat")
            if os.path.exists(vcvarsall):
                print(f"  Setting up {target.upper()} build environment via: {vcvarsall}")
                cmd = f'"{vcvarsall}" {vcvars_arg} >nul 2>&1 && set'
                result = subprocess.run(cmd, shell=True, capture_output=True, text=True)
                if result.returncode == 0:
                    for line in result.stdout.splitlines():
                        if "=" in line:
                            key, _, value = line.partition("=")
                            os.environ[key] = value
            args += [
                "-DCMAKE_SYSTEM_NAME=Windows",
                f"-DCMAKE_SYSTEM_PROCESSOR={processor}",
                f"-DCMAKE_C_COMPILER={cl_exe.replace(os.sep, '/')}",
                f"-DCMAKE_CXX_COMPILER={cl_exe.replace(os.sep, '/')}",
            ]
        else:
            print(f"  WARNING: {target.upper()} cross-compiler not found. Install "
                  f"'MSVC {target.upper()} build tools' in Visual Studio.")
    if build_tests:
        args += ["-DXENIA_BUILD_TESTS=ON"]
    if extra_args:
        args += extra_args

    return subprocess.call(args)


def get_build_bin_path(args):
    """Returns the path of the bin/ path with build results based on the
    configuration specified in the parsed arguments.

    Args:
      args: Parsed arguments.

    Returns:
      A full path for the bin folder.
    """
    config = args["config"].title()
    platform = "Windows" if sys.platform == "win32" else "Linux"
    build_dir = get_build_dir(args.get("target_arch"))
    # Multi-config: <build_dir>/bin/<Platform>/<Config>
    return os.path.join(self_path, build_dir, "bin", platform, config)


def create_clion_workspace():
    """Creates some basic workspace information inside the .idea directory for first start.
    """
    if os.path.exists(".idea"):
        # No first start
        return False
    print("Generating CLion workspace files...")
    # Might become easier in the future: https://youtrack.jetbrains.com/issue/CPP-7911

    # Set the location of the CMakeLists.txt
    os.mkdir(".idea")
    with open(os.path.join(".idea", "misc.xml"), "w") as f:
        f.write("""<?xml version="1.0" encoding="UTF-8"?>
<project version="4">
  <component name="CMakePythonSetting">
    <option name="pythonIntegrationState" value="YES" />
  </component>
  <component name="CMakeWorkspace" PROJECT_DIR="$PROJECT_DIR$" />
</project>
""")

    # Create workspace.xml file
    with open(os.path.join(".idea", "workspace.xml"), "w") as f:
        # Write CmakePresetLoader
        f.write("""<?xml version="1.0" encoding="UTF-8"?>
<project version="4">
  <component name="CMakePresetLoader"><![CDATA[{
  "useNewFormat": true
}]]></component>
""")
        f.write("""  <component name="CMakeReloadState">
    <option name="reloaded" value="true" />
  </component>
""")

        # Write ConfigurationManager
        f.write("""  <component name="CMakeRunConfigurationManager">\n""")
        f.write("    <generated>\n")
        # Loop over every entry
        for target in XENIA_TARGETS:
            f.write(f'      <config projectName="xenia" targetName="{target}" />\n')
        f.write("    </generated>\n")
        f.write("  </component>\n")

        # Write CMakeSettings
        f.write("""  <component name="CMakeSettings">\n""")
        f.write("    <configurations>\n")
        f.write("""      <configuration PROFILE_NAME="default - debug" ENABLED="true" FROM_PRESET="true" GENERATION_DIR="$PROJECT_DIR$/build" />\n""")
        f.write("""      <configuration PROFILE_NAME="default - release" ENABLED="true" FROM_PRESET="true" GENERATION_DIR="$PROJECT_DIR$/build" />\n""")
        f.write("""      <configuration PROFILE_NAME="default - checked" ENABLED="true" FROM_PRESET="true" GENERATION_DIR="$PROJECT_DIR$/build" />\n""")
        f.write("    </configurations>\n")
        f.write("  </component>\n")

        # Write RunManager
        # Write basic xenia-app manually
        f.write("""  <component name="RunManager" selected="CMake Application.xenia-app">\n""")
        f.write("""    <configuration default="true" type="CLionExternalRunConfiguration" factoryName="Application" REDIRECT_INPUT="false" ELEVATE="false" USE_EXTERNAL_CONSOLE="false" EMULATE_TERMINAL="false" PASS_PARENT_ENVS_2="true">\n""")
        f.write("""      <method v="2">\n""")
        f.write("""        <option name="CLION.EXTERNAL.BUILD" enabled="true" />\n""")
        f.write("""      </method>\n""")
        f.write("""    </configuration>\n""")

        for target in XENIA_TARGETS:
            if target != "xenia-app":
                f.write(f'    <configuration name="{target}" type="CMakeRunConfiguration" factoryName="Application" REDIRECT_INPUT="false" ELEVATE="false" USE_EXTERNAL_CONSOLE="false" EMULATE_TERMINAL="false" PASS_PARENT_ENVS_2="true" PROJECT_NAME="xenia" TARGET_NAME="{target}" CONFIG_NAME="default - debug">\n')
            else:
                f.write(f'    <configuration name="{target}" type="CMakeRunConfiguration" factoryName="Application" REDIRECT_INPUT="false" ELEVATE="false" USE_EXTERNAL_CONSOLE="false" EMULATE_TERMINAL="false" PASS_PARENT_ENVS_2="true" PROJECT_NAME="xenia" TARGET_NAME="{target}" CONFIG_NAME="default - debug" RUN_TARGET_PROJECT_NAME="xenia" RUN_TARGET_NAME="{target}">\n')

            f.write("""      <method v="2">\n""")
            f.write("""        <option name="com.jetbrains.cidr.execution.CidrBuildBeforeRunTaskProvider$BuildBeforeRunTask" enabled="true" />\n""")
            f.write("""      </method>\n""")
            f.write("""    </configuration>\n""")

        # Write itemvalue list
        f.write("""    <list>\n""")
        for target in XENIA_TARGETS:
            f.write(f'      <item itemvalue="CMake Application.{target}" />\n')

        f.write("""    </list>\n""")
        f.write("""  </component>\n""")
        f.write("""</project>\n""")

    os.makedirs(os.path.join(".idea", "codeStyles"), exist_ok=True)
    with open(os.path.join(".idea", "codeStyles", "Project.xml"), "w") as f:
        f.write("""<component name="ProjectCodeStyleConfiguration">
  <code_scheme name="Project">
    <RiderCodeStyleSettings>
      <option name="/Default/CodeStyle/CodeFormatting/CppClangFormat/EnableClangFormatSupport/@EntryValue" value="true" type="bool" />
    </RiderCodeStyleSettings>
    <clangFormatSettings>
      <option name="ENABLED" value="true" />
    </clangFormatSettings>
  </code_scheme>
</component>""")
    return True


def discover_commands(subparsers):
    """Looks for all commands and returns a dictionary of them.
    In the future commands could be discovered on disk.

    Args:
      subparsers: Argument subparsers parent used to add command parsers.

    Returns:
      A dictionary containing name-to-Command mappings.
    """
    commands = {
        "setup": SetupCommand(subparsers),
        "pull": PullCommand(subparsers),
        "configure": ConfigureCommand(subparsers),
        "build": BuildCommand(subparsers),
        "buildshaders": BuildShadersCommand(subparsers),
        "devenv": DevenvCommand(subparsers),
        "gentests": GenTestsCommand(subparsers),
        "test": TestCommand(subparsers),
        "gputest": GpuTestCommand(subparsers),
        "clean": CleanCommand(subparsers),
        "nuke": NukeCommand(subparsers),
        "cleangenerated": CleanGeneratedCommand(subparsers),
        "lint": LintCommand(subparsers),
        "format": FormatCommand(subparsers),
        "style": StyleCommand(subparsers),
        "tidy": TidyCommand(subparsers),
        "stub": StubCommand(subparsers),
        }
    return commands


class Command(object):
    """Base type for commands.
    """

    def __init__(self, subparsers, name, help_short=None, help_long=None,
                 *args, **kwargs):
        """Initializes a command.

        Args:
          subparsers: Argument subparsers parent used to add command parsers.
          name: The name of the command exposed to the management script.
          help_short: Help text printed alongside the command when queried.
          help_long: Extended help text when viewing command help.
        """
        self.name = name
        self.help_short = help_short
        self.help_long = help_long

        self.parser = subparsers.add_parser(name,
                                            help=help_short,
                                            description=help_long)
        self.parser.set_defaults(command_handler=self)

    def execute(self, args, pass_args, cwd):
        """Executes the command.

        Args:
          args: Arguments hash for the command.
          pass_args: Arguments list to pass to child commands.
          cwd: Current working directory.

        Returns:
          Return code of the command.
        """
        return 1


class SetupCommand(Command):
    """'setup' command.
    """

    def __init__(self, subparsers, *args, **kwargs):
        super(SetupCommand, self).__init__(
            subparsers,
            name="setup",
            help_short="Setup the build environment.",
            *args, **kwargs)
        self.parser.add_argument(
            "--target-arch", type=normalize_target_arch, default=None,
            help="Target architecture (arm64/aarch64, x64/amd64/x86_64/x86).")
        self.parser.add_argument(
            "--skip-deps", action="store_true",
            help="Don't install the system packages needed to build (Linux).")

    def execute(self, args, pass_args, cwd):
        print("Setting up the build environment...\n")

        # Setup submodules.
        print("- git submodule init / update...")
        if git_is_repository():
            git_submodule_update()
        else:
            print_warning("Git not available or not a repository. Dependencies may be missing.")
        if sys.platform == "linux" and not args["skip_deps"]:
            print("\n- installing system dependencies...")
            ret = install_linux_dependencies()
            if ret:
                print_status(ResultStatus.FAILURE)
                return ret

        print("\n- running cmake configure...")
        ret = run_cmake_configure(target_arch=args["target_arch"])
        print_status(ResultStatus.SUCCESS if not ret else ResultStatus.FAILURE)
        return ret


class PullCommand(Command):
    """'pull' command.
    """

    def __init__(self, subparsers, *args, **kwargs):
        super(PullCommand, self).__init__(
            subparsers,
            name="pull",
            help_short="Pulls the repo and all dependencies and rebases changes.",
            *args, **kwargs)
        self.parser.add_argument(
            "--merge", action="store_true",
             help=f"Merges on {default_branch} instead of rebasing.")

    def execute(self, args, pass_args, cwd):
        print("Pulling...\n")

        print(f"- switching to {default_branch}...")
        shell_call([
            "git",
            "checkout",
            default_branch,
            ])

        print("\n- pulling self...")
        if args["merge"]:
            shell_call([
                "git",
                "pull",
                ])
        else:
            shell_call([
                "git",
                "pull",
                "--rebase",
                ])

        print("\n- pulling dependencies...")
        git_submodule_update()

        print("\n- running cmake configure...")
        if run_cmake_configure() == 0:
            print_status(ResultStatus.SUCCESS)

        return 0


class ConfigureCommand(Command):
    """'configure' command: runs cmake configure.
    """

    def __init__(self, subparsers, *args, **kwargs):
        super(ConfigureCommand, self).__init__(
            subparsers,
            name="configure",
            help_short="Runs cmake configure to update all projects.",
            *args, **kwargs)
        self.parser.add_argument(
            "--cc", choices=["clang", "gcc", "msc"], default=None, help="Compiler toolchain")
        self.parser.add_argument(
            "--build-tests", action="store_true", default=False,
            help="Enables building test suites.")
        self.parser.add_argument(
            "--target-arch", type=normalize_target_arch, default=None,
            help="Target architecture (arm64/aarch64, x64/amd64/x86_64/x86).")

    def execute(self, args, pass_args, cwd):
        print("Running cmake configure...\n")
        ret = run_cmake_configure(cc=args["cc"],
                                  build_tests=args["build_tests"],
                                  target_arch=args["target_arch"])
        print_status(ResultStatus.SUCCESS if not ret else ResultStatus.FAILURE)

        return ret


class BaseBuildCommand(Command):
    """Base command for things that require building.
    """

    def __init__(self, subparsers, *args, **kwargs):
        super(BaseBuildCommand, self).__init__(
            subparsers,
            *args, **kwargs)
        self.parser.add_argument(
            "--cc", choices=["clang", "gcc", "msc"], default=None, help="Compiler toolchain")
        self.parser.add_argument(
            "--config", choices=["checked", "debug", "release"], default="debug",
            type=str.lower, help="Chooses the build configuration.")
        self.parser.add_argument(
            "--target", action="append", default=[],
            help="Builds only the given target(s).")
        self.parser.add_argument(
            "--force", action="store_true",
            help="Forces a full rebuild.")
        self.parser.add_argument(
            "--no-configure", action="store_true",
            help="Skips running cmake configure before building.")
        self.parser.add_argument(
            "--build-tests", action="store_true", default=False,
            help="Enables building test suites.")
        self.parser.add_argument(
            "--cmake-define", dest="cmake_defines", action="append",
            default=[], metavar="KEY=VALUE",
            help="Pass a CMake define (e.g. --cmake-define CMAKE_CXX_FLAGS=/DUSE_BCRYPT_RSA).")
        self.parser.add_argument(
            "--target-arch", type=normalize_target_arch, default=None,
            help="Target architecture (arm64/aarch64, x64/amd64/x86_64/x86).")
        self.parser.add_argument(
            "-j", "--jobs", type=int, default=None, metavar="N",
            help="Number of parallel build jobs (default: build tool's default).")

    def execute(self, args, pass_args, cwd):
        config = args["config"].title()

        extra_args = [f"-D{d}" for d in args["cmake_defines"]]

        if not args["no_configure"]:
            print("- running cmake configure...")
            ret = run_cmake_configure(build_type=config, cc=args["cc"],
                                      build_tests=args["build_tests"],
                                      target_arch=args["target_arch"],
                                      extra_args=extra_args)
            if ret:
                return ret
            print("")

        build_dir = get_build_dir(args.get("target_arch"))
        print("- building (%s):%s..." % (
            "all" if not len(args["target"]) else ", ".join(args["target"]),
            args["config"]))
        build_args = [
            "cmake",
            "--build", build_dir,
            "--config", config,
        ]
        if args["target"]:
            for target in args["target"]:
                build_args += ["--target", target]
        if args["force"]:
            build_args += ["--clean-first"]
        if args["jobs"] is not None:
            build_args += ["--parallel", str(args["jobs"])]
        result = subprocess.call(build_args + pass_args)
        if result != 0:
            print_error("Build failed with one or more errors.")
        return result


def format_duration(seconds):
    """Formats a duration as e.g. "1h 02m 05s", "2m 05s" or "5.3s".
    """
    if seconds < 60:
        return f"{seconds:.1f}s"
    minutes, seconds = divmod(int(seconds), 60)
    hours, minutes = divmod(minutes, 60)
    if hours:
        return f"{hours}h {minutes:02}m {seconds:02}s"
    return f"{minutes}m {seconds:02}s"


class BuildCommand(BaseBuildCommand):
    """'build' command.
    """

    def __init__(self, subparsers, *args, **kwargs):
        super(BuildCommand, self).__init__(
            subparsers,
            name="build",
            help_short="Builds the project with the default toolchain.",
            *args, **kwargs)

    def execute(self, args, pass_args, cwd):
        print(f"Building {args['config']}...\n")

        start_time = monotonic()
        result = super(BuildCommand, self).execute(args, pass_args, cwd)
        print(f"\nBuild took {format_duration(monotonic() - start_time)}")

        print_status(ResultStatus.SUCCESS if not result else ResultStatus.FAILURE)

        return result


class BuildShadersCommand(Command):
    """'buildshaders' command.
    """

    def __init__(self, subparsers, *args, **kwargs):
        super(BuildShadersCommand, self).__init__(
            subparsers,
            name="buildshaders",
            help_short="Generates shader binaries for inclusion in C++ files.",
            help_long="""
            Generates the shader binaries under src/*/shaders/bytecode/.
            Run after modifying any .hs/vs/ds/gs/ps/cs.glsl/hlsl/xesl files.
            Direct3D shaders can be built only on a Windows host.
            """,
            *args, **kwargs)
        self.parser.add_argument(
            "--target", action="append", choices=["dxbc", "spirv"], default=[],
            help="Builds only the given target(s).")

    def execute(self, args, pass_args, cwd):
        return build_shaders(args["target"])


def build_shaders(targets=None):
    """Builds shader bytecode. Called by BuildShadersCommand.

    Delegates to the per-file compile scripts in tools/build/.

    Args:
        targets: List of targets ("dxbc", "spirv"), or None/empty for all.

    Returns:
        0 on success, non-zero on error.
    """
    # Check if shaders need rebuilding by comparing source vs generated timestamps
    gpu_shaders = "src/xenia/gpu/shaders"
    ui_shaders = "src/xenia/ui/shaders"
    # DXBC directories only on Windows, SPIR-V everywhere
    bytecode_dirs = [
        "src/xenia/gpu/shaders/bytecode/vulkan_spirv",
        "src/xenia/ui/shaders/bytecode/vulkan_spirv",
    ]
    if sys.platform == "win32":
        bytecode_dirs.extend([
            "src/xenia/gpu/shaders/bytecode/d3d12_5_1",
            "src/xenia/ui/shaders/bytecode/d3d12_5_1",
        ])

    newest_source = max(get_dir_newest_mtime(gpu_shaders),
                       get_dir_newest_mtime(ui_shaders))
    oldest_generated = min((get_dir_oldest_mtime(d) for d in bytecode_dirs),
                          default=0)

    # If oldest_generated is inf, bytecode doesn't exist - need to generate
    if oldest_generated != float('inf') and newest_source <= oldest_generated:
        print("Shaders are up-to-date, skipping generation.")
        return 0

    # Clean old bytecode before regenerating to remove stale files from deleted sources
    clean_shader_bytecode()

    src_paths = [os.path.join(root, name)
                 for root, dirs, files in os.walk("src")
                 for name in files
                 if (name.endswith(".glsl") or
                     name.endswith(".hlsl") or
                     name.endswith(".xesl"))]
    if targets is None:
        targets = []
    all_targets = len(targets) == 0

    valid_stages = ["vs", "hs", "ds", "gs", "ps", "cs"]
    compile_spirv = os.path.join(self_path, "tools", "build", "compile_shader_spirv.py")
    compile_dxbc = os.path.join(self_path, "tools", "build", "compile_shader_dxbc.py")

    # Direct3D DXBC (Windows only).
    if (all_targets or "dxbc" in targets) and sys.platform == "win32":
        print("Building Direct3D 12 Shader Model 5.1 DXBC shaders...")
        for src_path in src_paths:
            src_name = os.path.basename(src_path)
            if ((not src_name.endswith(".hlsl") and
                 not src_name.endswith(".xesl")) or
                len(src_name) <= 8 or src_name[-8] != "."):
                continue
            identifier = src_name[:-5].replace(".", "_")
            if identifier[-2:] not in valid_stages:
                continue
            src_dir = os.path.dirname(src_path)
            output = os.path.join(src_dir, "bytecode", "d3d12_5_1", f"{identifier}.h")
            print(f"- {src_path} > d3d12_5_1")
            result = subprocess.call([sys.executable, compile_dxbc, src_path, output])
            if result != 0:
                return result

    # Vulkan SPIR-V.
    if all_targets or "spirv" in targets:
        print("Building Vulkan SPIR-V shaders...")
        for src_path in src_paths:
            src_name = os.path.basename(src_path)
            if ((not src_name.endswith(".glsl") and
                 not src_name.endswith(".xesl")) or
                len(src_name) <= 8 or src_name[-8] != "."):
                continue
            identifier = src_name[:-5].replace(".", "_")
            if identifier[-2:] not in valid_stages:
                continue
            src_dir = os.path.dirname(src_path)
            output = os.path.join(src_dir, "bytecode", "vulkan_spirv", f"{identifier}.h")
            print(f"- {src_path} > vulkan_spirv")
            result = subprocess.call([sys.executable, compile_spirv, src_path, output])
            if result != 0:
                return result

    return 0


class TestCommand(BaseBuildCommand):
    """'test' command.
    """

    def __init__(self, subparsers, *args, **kwargs):
        super(TestCommand, self).__init__(
            subparsers,
            name="test",
            help_short="Builds and runs automated tests.",
            help_long="""
            To pass arguments to the test executables separate them with `--`.
            For example, you can run only the instr_foo.s tests with:
              $ xb test -- instr_foo
            """,
            *args, **kwargs)
        self.parser.add_argument(
            "--no_build", action="store_true",
            help="Don't build before running tests.")
        self.parser.add_argument(
            "--continue", action="store_true",
            help="Don't stop when a test errors, but continue running all.")

    def execute(self, args, pass_args, cwd):
        print("Testing...\n")

        # The test executables that will be built and run.
        test_targets = args["target"] or [
            "xenia-base-tests",
            "xenia-cpu-tests",
            "xenia-kernel-tests",
            ]
        args["target"] = test_targets
        # Test targets only exist when XENIA_BUILD_TESTS is enabled.
        args["build_tests"] = True

        # Build all targets (if desired).
        if not args["no_build"]:
            result = super(TestCommand, self).execute(args, [], cwd)
            if result:
                print("Failed to build, aborting test run.")
                return result

        # Ensure all targets exist before we run.
        test_executables = [
            get_bin(os.path.join(get_build_bin_path(args), test_target))
            for test_target in test_targets]
        for i in range(0, len(test_targets)):
            if test_executables[i] is None:
                print_error(f"Unable to find {test_targets[i]} - build it.")
                return 1

        # Prepare environment with Qt bin directory in PATH if available
        test_env = dict(os.environ)
        qt_dir = os.environ.get("QT_DIR")
        if qt_dir and sys.platform == "win32":
            qt_bin = os.path.join(qt_dir, "bin")
            if os.path.exists(qt_bin):
                test_env["PATH"] = f"{qt_bin}{os.pathsep}{test_env['PATH']}"
                print(f"- Qt bin directory added to PATH: {qt_bin}\n")

        # Run tests.
        any_failed = False
        for test_executable in test_executables:
            print(f"- {test_executable}")
            result = subprocess.call([test_executable] + pass_args, env=test_env)
            if result:
                any_failed = True
                if args["continue"]:
                    print_error("test failed but continuing due to --continue.")
                else:
                    print_error("test failed, aborting, use --continue to keep going.")
                    return result

        if any_failed:
            print_error("one or more tests failed.")
            result = 1
        return result


class GenTestsCommand(Command):
    """'gentests' command.
    """

    def __init__(self, subparsers, *args, **kwargs):
        super(GenTestsCommand, self).__init__(
            subparsers,
            name="gentests",
            help_short="Generates test binaries.",
            help_long="""
            Generates test binaries (under src/xenia/cpu/ppc/testing/bin/).
            Run after modifying test .s files.
            """,
            *args, **kwargs)

    def process_src_file(test_bin, ppc_as, ppc_objdump, ppc_ld, ppc_nm, src_file):
        def make_unix_path(p):
            """Forces a unix path separator style, as required by binutils.
            """
            return p.replace(os.sep, "/")

        src_name = os.path.splitext(os.path.basename(src_file))[0]
        obj_file = f"{os.path.join(test_bin, src_name)}.o"
        shell_call([
            ppc_as,
            "-a32",
            "-be",
            "-mregnames",
            "-ma2",
            "-maltivec",
            "-mvsx",
            "-mvmx128",
            "-R",
            f"-o{make_unix_path(obj_file)}",
            make_unix_path(src_file),
            ])
        dis_file = f"{os.path.join(test_bin, src_name)}.dis"
        shell_call([
            ppc_objdump,
            "--adjust-vma=0x100000",
            "-Ma2",
            "-Mvmx128",
            "-D",
            "-EB",
            make_unix_path(obj_file),
            ], stdout_path=dis_file)
        # Eat the first 4 lines to kill the file path that'll differ across machines.
        with open(dis_file) as f:
            dis_file_lines = f.readlines()
        with open(dis_file, "w") as f:
            f.writelines(dis_file_lines[4:])
        shell_call([
            ppc_ld,
            "-A powerpc:common32",
            "-melf32ppc",
            "-EB",
            "-nostdlib",
            "--oformat=binary",
            "-Ttext=0x80000000",
            "-e0x80000000",
            f"-o{make_unix_path(os.path.join(test_bin, src_name))}.bin",
            make_unix_path(obj_file),
            ])
        shell_call([
            ppc_nm,
            "--numeric-sort",
            make_unix_path(obj_file),
            ], stdout_path=f"{os.path.join(test_bin, src_name)}.map")

        return src_file

    def execute(self, args, pass_args, cwd):
        print("Generating test binaries...\n")

        # Use the same binutils path on all platforms
        binutils_path = os.path.join("third_party", "binutils", "bin")

        ppc_as = os.path.join(binutils_path, "powerpc-none-elf-as")
        ppc_ld = os.path.join(binutils_path, "powerpc-none-elf-ld")
        ppc_objdump = os.path.join(binutils_path, "powerpc-none-elf-objdump")
        ppc_nm = os.path.join(binutils_path, "powerpc-none-elf-nm")

        # Check if binutils exists (with .exe on Windows)
        ppc_as_check = ppc_as + (".exe" if sys.platform == "win32" else "")
        if not os.path.exists(ppc_as_check):
            print("Binaries are missing, binutils build required\n")
            binutils_dir = os.path.join("third_party", "binutils")
            shell_script = "build.sh"

            # Save current directory
            original_dir = os.getcwd()

            if sys.platform == "linux":
                # Set executable bit for build script before running it
                os.chdir(binutils_dir)
                os.chmod(shell_script, stat.S_IRUSR | stat.S_IWUSR |
                         stat.S_IXUSR | stat.S_IRGRP | stat.S_IROTH)
                shell_call([f"./{shell_script}"])
                os.chdir(original_dir)
            elif sys.platform == "win32":
                # On Windows, add Cygwin to PATH and run bash
                cygwin_bin = r"C:\cygwin64\bin"
                os.environ["PATH"] = f"{cygwin_bin}{os.pathsep}{os.environ['PATH']}"
                os.chdir(binutils_dir)
                shell_call(["bash", shell_script])
                os.chdir(original_dir)

        test_src = os.path.join("src", "xenia", "cpu", "ppc", "testing")
        test_bin = os.path.join(test_src, "bin")

        # Ensure the test output path exists.
        if not os.path.exists(test_bin):
            os.mkdir(test_bin)

        src_files = [os.path.join(root, name)
                     for root, dirs, files in os.walk("src")
                     for name in files
                     if (name.startswith("instr_") or name.startswith("seq_"))
                     and name.endswith((".s"))]

        any_errors = False

        pool_func = partial(GenTestsCommand.process_src_file, test_bin, ppc_as, ppc_objdump, ppc_ld, ppc_nm)
        with Pool() as pool:
            for src_file in pool.imap_unordered(pool_func, src_files):
                print(f"- {src_file}")

        if any_errors:
            print_error("failed to build one or more tests.")
            return 1

        return 0


class GpuTestCommand(BaseBuildCommand):
    """'gputest' command.
    """

    def __init__(self, subparsers, *args, **kwargs):
        super(GpuTestCommand, self).__init__(
            subparsers,
            name="gputest",
            help_short="Runs automated GPU diff tests against reference imagery.",
            help_long="""
            To pass arguments to the test executables separate them with `--`.
            """,
            *args, **kwargs)
        self.parser.add_argument(
            "--no_build", action="store_true",
            help="Don't build before running tests.")
        self.parser.add_argument(
            "--update_reference_files", action="store_true",
            help="Update all reference imagery.")
        self.parser.add_argument(
            "--generate_missing_reference_files", action="store_true",
            help="Create reference files for new traces.")

    def execute(self, args, pass_args, cwd):
        print("Testing...\n")

        # The test executables that will be built and run.
        test_targets = args["target"] or [
            "xenia-gpu-vulkan-trace-dump",
            ]
        args["target"] = test_targets

        # Build all targets (if desired).
        if not args["no_build"]:
            result = super(GpuTestCommand, self).execute(args, [], cwd)
            if result:
                print("Failed to build, aborting test run.")
                return result

        # Ensure all targets exist before we run.
        test_executables = [
            get_bin(os.path.join(get_build_bin_path(args), test_target))
            for test_target in test_targets]
        for i in range(0, len(test_targets)):
            if test_executables[i] is None:
                print_error(f"Unable to find {test_targets[i]} - build it.")
                return 1

        output_path = os.path.join(self_path, "build", "gputest")
        if os.path.isdir(output_path):
            rmtree(output_path)
        os.makedirs(output_path)
        print(f"Running tests and outputting to {output_path}...")

        reference_trace_root = os.path.join(self_path, "testdata",
                                            "reference-gpu-traces")

        # Run tests.
        any_failed = False
        result = shell_call([
            sys.executable,
            os.path.join(self_path, "tools", "gpu-trace-diff.py"),
            f"--executable={test_executables[0]}",
            f"--trace_path={os.path.join(reference_trace_root, 'traces')}",
            f"--output_path={output_path}",
            f"--reference_path={os.path.join(reference_trace_root, 'references')}",
            ] + (["--generate_missing_reference_files"] if args["generate_missing_reference_files"] else []) +
                (["--update_reference_files"] if args["update_reference_files"] else []) +
                            pass_args,
                            throw_on_error=False)
        if result:
            any_failed = True

        if any_failed:
            print_error("one or more tests failed.")
            result = 1
        print(f"Check {output_path}/results.html for more details.")
        return result


class CleanCommand(Command):
    """'clean' command.
    """

    def __init__(self, subparsers, *args, **kwargs):
        super(CleanCommand, self).__init__(
            subparsers,
            name="clean",
            help_short="Removes intermediate files and build outputs.",
            *args, **kwargs)

    def execute(self, args, pass_args, cwd):
        print("Cleaning build artifacts...")
        # Clean all build directories
        for build_dir in ["build", "build-arm64"]:
            if os.path.isdir(build_dir):
                print(f"- cleaning {build_dir}...")
                subprocess.call(["cmake", "--build", build_dir, "--target", "clean"])

        # Also clean generated files
        clean_generated_files()

        print_status(ResultStatus.SUCCESS)
        return 0


def clean_shader_bytecode():
    """Removes generated shader bytecode files."""
    bytecode_dirs = [
        "src/xenia/gpu/shaders/bytecode/d3d12_5_1",
        "src/xenia/gpu/shaders/bytecode/vulkan_spirv",
        "src/xenia/ui/shaders/bytecode/d3d12_5_1",
        "src/xenia/ui/shaders/bytecode/vulkan_spirv",
    ]
    for bytecode_dir in bytecode_dirs:
        if os.path.isdir(bytecode_dir):
            print(f"- removing {bytecode_dir}/...")
            rmtree(bytecode_dir)


def clean_generated_files():
    """Removes generated shader bytecode files."""
    clean_shader_bytecode()


class NukeCommand(Command):
    """'nuke' command.
    """

    def __init__(self, subparsers, *args, **kwargs):
        super(NukeCommand, self).__init__(
            subparsers,
            name="nuke",
            help_short="Removes all build/ output.",
            *args, **kwargs)

    def execute(self, args, pass_args, cwd):
        print("Cleaning build artifacts...\n"
              "- removing build/...")
        if os.path.isdir("build/"):
            rmtree("build/")

        # Clean generated files
        clean_generated_files()

        print(f"\n- git reset to {default_branch}...")
        shell_call([
            "git",
            "reset",
            "--hard",
            default_branch,
            ])

        print("\n- running cmake configure...")
        run_cmake_configure()

        print_status(ResultStatus.SUCCESS)
        return 0


class CleanGeneratedCommand(Command):
    """'cleangenerated' command.
    """

    def __init__(self, subparsers, *args, **kwargs):
        super(CleanGeneratedCommand, self).__init__(
            subparsers,
            name="cleangenerated",
            help_short="Removes generated shader bytecode files.",
            *args, **kwargs)

    def execute(self, args, pass_args, cwd):
        print("Cleaning generated files...")
        clean_generated_files()
        print_status(ResultStatus.SUCCESS)
        return 0



def find_xenia_source_files():
    """Gets all xenia source files in the project.

    Returns:
      A list of file paths.
    """
    return [os.path.join(root, name)
            for root, dirs, files in os.walk("src")
            for name in files
            if name.endswith((".cc", ".c", ".h", ".inl", ".inc"))]


class LintCommand(Command):
    """'lint' command.
    """

    def __init__(self, subparsers, *args, **kwargs):
        super(LintCommand, self).__init__(
            subparsers,
            name="lint",
            help_short="Checks for lint errors with clang-format.",
            *args, **kwargs)
        self.parser.add_argument(
            "--all", action="store_true",
            help="Lint all files, not just those changed.")
        self.parser.add_argument(
            "--origin", action="store_true",
            help=f"Lints all files changed relative to origin/{default_branch}.")

    def execute(self, args, pass_args, cwd):
        clang_format_binary = get_clang_format_binary()

        difftemp = ".difftemp.txt"

        if args["all"]:
            all_files = find_xenia_source_files()
            all_files.sort()
            print(f"- linting {len(all_files)} files")
            any_errors = False
            for file_path in all_files:
                if os.path.exists(difftemp): os.remove(difftemp)
                ret = shell_call([
                    clang_format_binary,
                    "-output-replacements-xml",
                    "-style=file",
                    file_path,
                    ], throw_on_error=False, stdout_path=difftemp)
                with open(difftemp) as f:
                    had_errors = "<replacement " in f.read()
                if os.path.exists(difftemp): os.remove(difftemp)
                if had_errors:
                    any_errors = True
                    print(f"\n{file_path}")
                    shell_call([
                        clang_format_binary,
                        "-style=file",
                        file_path,
                        ], throw_on_error=False, stdout_path=difftemp)
                    shell_call([
                        sys.executable,
                        "tools/diff.py",
                        file_path,
                        difftemp,
                        difftemp,
                        ])
                    shell_call([
                        "type" if sys.platform == "win32" else "cat",
                        difftemp,
                        ], shell=True if sys.platform == "win32" else False)
                    if os.path.exists(difftemp):
                        os.remove(difftemp)
                    print("")
            if any_errors:
                print("\nERROR: 1+ diffs. Stage changes and run 'xb format' to fix.")
                return 1
            else:
                print("\nLinting completed successfully.")
                return 0
        else:
            print("- git-clang-format --diff")
            if os.path.exists(difftemp): os.remove(difftemp)
            ret = shell_call([
                sys.executable,
                "third_party/clang-format/git-clang-format",
                f"--binary={clang_format_binary}",
                f"--commit={'origin/canary_experimental' if args['origin'] else 'HEAD'}",
                "--style=file",
                "--diff",
                ], throw_on_error=False, stdout_path=difftemp)
            with open(difftemp) as f:
                contents = f.read()
                not_modified = "no modified files" in contents
                not_modified = not_modified or "did not modify" in contents
                f.close()
            if os.path.exists(difftemp): os.remove(difftemp)
            if not not_modified:
                any_errors = True
                print("")
                shell_call([
                    sys.executable,
                    "third_party/clang-format/git-clang-format",
                    f"--binary={clang_format_binary}",
                    f"--commit={'origin/canary_experimental' if args['origin'] else 'HEAD'}",
                    "--style=file",
                    "--diff",
                    ])
                print_error("1+ diffs. Stage changes and run 'xb format' to fix.")
                return 1
            else:
                print("Linting completed successfully.")
                return 0


class FormatCommand(Command):
    """'format' command.
    """

    def __init__(self, subparsers, *args, **kwargs):
        super(FormatCommand, self).__init__(
            subparsers,
            name="format",
            help_short="Reformats staged code with clang-format.",
            *args, **kwargs)
        self.parser.add_argument(
            "--all", action="store_true",
            help="Format all files, not just those changed.")
        self.parser.add_argument(
            "--origin", action="store_true",
            help=f"Formats all files changed relative to origin/{default_branch}.")

    def execute(self, args, pass_args, cwd):
        clang_format_binary = get_clang_format_binary()

        if args["all"]:
            all_files = find_xenia_source_files()
            all_files.sort()
            print(f"- clang-format [{len(all_files)} files]")
            any_errors = False
            for file_path in all_files:
                ret = shell_call([
                    clang_format_binary,
                    "-i",
                    "-style=file",
                    file_path,
                    ], throw_on_error=False)
                if ret:
                    any_errors = True
            if any_errors:
                print("\nERROR: 1+ clang-format calls failed."
                      " Ensure all files are staged.")
                return 1
            else:
                print("\nFormatting completed successfully.")
                return 0
        else:
            print("- git-clang-format")
            ret = shell_call([
                sys.executable,
                "third_party/clang-format/git-clang-format",
                f"--binary={clang_format_binary}",
                f"--commit={'origin/canary_experimental' if args['origin'] else 'HEAD'}",
                ], throw_on_error=False)
            if ret != 0:
                print("\nFiles were formatted. Please stage the changes:")
                print("  git status")
                print("  git add <files>")
                return 1
            print("")

        return 0


# TODO(benvanik): merge into linter, or as lint --anal?
class StyleCommand(Command):
    """'style' command.
    """

    def __init__(self, subparsers, *args, **kwargs):
        super(StyleCommand, self).__init__(
            subparsers,
            name="style",
            help_short="Runs the style checker on all code.",
            *args, **kwargs)

    def execute(self, args, pass_args, cwd):
        all_files = [file_path for file_path in find_xenia_source_files()
                     if not file_path.endswith("_test.cc")]
        print(f"- cpplint [{len(all_files)} files]")
        ret = shell_call([
            sys.executable,
            "third_party/cpplint/cpplint.py",
            "--output=vs7",
            #"--linelength=80",
            "--filter=-build/c++11,+build/include_alpha",
            "--root=src",
            ] + all_files, throw_on_error=False)
        if ret:
            print("\nERROR: 1+ cpplint calls failed.")
            return 1
        else:
            print("\nStyle linting completed successfully.")
            return 0


# TODO(benvanik): merge into linter, or as lint --anal?
class TidyCommand(Command):
    """'tidy' command.
    """

    def __init__(self, subparsers, *args, **kwargs):
        super(TidyCommand, self).__init__(
            subparsers,
            name="tidy",
            help_short="Runs the clang-tidy checker on all code.",
            *args, **kwargs)
        self.parser.add_argument(
            "--fix", action="store_true",
            help="Applies suggested fixes, where possible.")
        self.parser.add_argument(
            "-j", "--jobs", type=int, default=os.cpu_count() or 1,
            help="Number of files to check at once (default: all CPU cores).")
        self.parser.add_argument(
            "files", nargs="*",
            help="Source files to check (default: every .cc file under src).")

    def execute(self, args, pass_args, cwd):
        clang_tidy = get_clang_tidy_binary()
        if not clang_tidy:
            return 1

        # clang-tidy reads the compile flags from compile_commands.json, which
        # CMake writes to the build directory when asked to.
        ret = run_cmake_configure(
            extra_args=["-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"])
        if ret:
            print_error("cmake configure failed.")
            return ret
        database_dir = write_single_config_compile_database(get_build_dir())
        if not database_dir:
            print_error("cmake didn't write compile_commands.json.")
            return 1

        # On Windows the database holds cl.exe commands. Flags such as /GL and
        # /MP do nothing under clang, which reports them as errors, and files
        # with errors get no fixes. MSVC's offsetof is a reinterpret_cast that
        # clang can't evaluate in static_assert or template arguments, so use
        # the builtin one.
        extra_args = []
        if sys.platform == "win32":
            extra_args = [
                "--extra-arg=-Wno-unused-command-line-argument",
                "--extra-arg=-D_CRT_USE_BUILTIN_OFFSETOF",
            ]

        if args["files"]:
            missing = [file_path for file_path in args["files"]
                       if not os.path.isfile(file_path)]
            if missing:
                print_error(f"Not found: {' '.join(missing)}")
                return 1
            all_files = [os.path.normpath(file_path)
                         for file_path in args["files"]]
        else:
            # Tidy only likes .cc files.
            all_files = [file_path for file_path in find_xenia_source_files()
                         if file_path.endswith(".cc") and
                         not file_path.endswith("_test.cc")]

        # The checks come from .clang-tidy in the repository root.
        command = [clang_tidy, "-p", database_dir, *extra_args]
        if args["fix"]:
            command.append("-fix")

        # Safe with --fix only because .clang-tidy sets no HeaderFilterRegex,
        # so no two runs fix the same header.
        jobs = max(1, args["jobs"])

        def run_tidy(file):
            result = subprocess.run([*command, file], stdout=subprocess.PIPE,
                                    stderr=subprocess.STDOUT, text=True,
                                    errors="replace")
            return result.returncode, result.stdout

        # Output is printed per file once it finishes, so runs don't interleave.
        any_errors = False
        with ThreadPoolExecutor(max_workers=jobs) as executor:
            futures = {executor.submit(run_tidy, file): file
                       for file in all_files}
            try:
                for done, future in enumerate(as_completed(futures), 1):
                    ret, output = future.result()
                    print(f"- [{done}/{len(all_files)}] clang-tidy "
                          f"{futures[future]}", flush=True)
                    if output:
                        print(output.rstrip(), flush=True)
                    if ret:
                        any_errors = True
            except KeyboardInterrupt:
                executor.shutdown(wait=False, cancel_futures=True)
                raise

        if any_errors:
            print("\nERROR: 1+ clang-tidy calls failed.")
            return 1
        else:
            print("\nTidy completed successfully.")
            return 0

class StubCommand(Command):
    """'stub' command.
    """

    def __init__(self, subparsers, *args, **kwargs):
        super(StubCommand, self).__init__(
            subparsers,
            name="stub",
            help_short="Create new file(s) in the xenia source tree and run cmake configure",
            *args, **kwargs)
        self.parser.add_argument(
            "--file", default=None,
            help="Generate a source file at the provided location in the source tree")
        self.parser.add_argument(
            "--class", default=None,
            help="Generate a class pair (.cc/.h) at the provided location in the source tree")

    def execute(self, args, pass_args, cwd):
        root = os.path.dirname(os.path.realpath(__file__))
        source_root = os.path.join(root, os.path.normpath("src/xenia"))

        if args["class"]:
            path = os.path.normpath(os.path.join(source_root, args["class"]))
            target_dir = os.path.dirname(path)
            class_name = os.path.basename(path)

            status = generate_source_class(path)
            if status > 0:
                return status

            print(f"Created class '{class_name}' at {target_dir}")

        elif args["file"]:
            path = os.path.normpath(os.path.join(source_root, args["file"]))
            target_dir = os.path.dirname(path)
            file_name = os.path.basename(path)

            status = generate_source_file(path)
            if status > 0:
                return status

            print(f"Created file '{file_name}' at {target_dir}")

        else:
            print_error("Please specify a file/class to generate")
            return 1

        # Reconfigure to pick up the new source file.
        run_cmake_configure()
        return 0


def find_vs_ide(requires=None):
    """Returns (devenv_path, install_path, product_line_version) for the newest
    Visual Studio IDE (Build Tools have no devenv.exe), or None.

    The solution is generated for this same instance: newer Build Tools can win
    vswhere's -latest while the IDE is older, and an older IDE cannot open a
    solution generated for a newer VS.
    """
    args = [os.path.join(self_path, "tools", "vswhere", "vswhere.exe"),
            "-version", "[17,)", "-latest", "-prerelease", "-format", "json",
            "-utf8", "-products",
            "Microsoft.VisualStudio.Product.Enterprise",
            "Microsoft.VisualStudio.Product.Professional",
            "Microsoft.VisualStudio.Product.Community"]
    if requires:
        args += ["-requires", requires]
    try:
        instances = jsonloads(subprocess.check_output(args, encoding="utf-8") or "[]")
    except (OSError, subprocess.CalledProcessError, ValueError):
        return None
    for instance in instances:
        install_path = instance.get("installationPath", "")
        devenv = os.path.join(install_path, "Common7", "IDE", "devenv.exe")
        if install_path and os.path.isfile(devenv):
            version = int(instance.get("catalog", {}).get(
                "productLineVersion", VSVERSION_MINIMUM))
            return devenv, install_path, version
    return None


def find_clion_binary():
    """Returns the CLion launcher found on PATH, or None.

    shutil.which applies PATHEXT on Windows, so clion64.exe / clion.cmd are
    found rather than JetBrains Toolbox's extensionless bash stub.
    """
    candidates = ("clion64", "clion") if sys.platform == "win32" else ("clion", "clion.sh")
    for candidate in candidates:
        path = which(candidate)
        if path:
            return path
    return None


def clion_toolchain_status():
    """Returns "missing" if CLion has no MSVC toolchain, "stale" if every MSVC
    toolchain points at a VS installation without vcvarsall.bat, else None
    (usable or unknown). Read-only check of CLion's global config.
    """
    if sys.platform != "win32" or not os.environ.get("APPDATA"):
        return None
    configs = glob(os.path.join(os.environ["APPDATA"], "JetBrains", "CLion*",
                                "options", "windows", "toolchains.xml"))
    if not configs:
        return None
    try:
        # Most recently used install; a lexicographic sort breaks on 2025.10 vs 2025.2.
        toolchains = ElementTree.parse(max(configs, key=os.path.getmtime)).iter("toolchain")
        paths = [tc.get("toolSetPath") for tc in toolchains if tc.get("toolSetKind") == "MSVC"]
    except (OSError, ElementTree.ParseError):
        return None
    if not paths:
        return "missing"
    # An entry without a path is left to CLion's own detection.
    if all(path and not os.path.isfile(os.path.join(
            path, "VC", "Auxiliary", "Build", "vcvarsall.bat")) for path in paths):
        return "stale"
    return None


class DevenvCommand(Command):
    """'devenv' command.
    """

    def __init__(self, subparsers, *args, **kwargs):
        super(DevenvCommand, self).__init__(
            subparsers,
            name="devenv",
            help_short="Launches the development environment.",
            *args, **kwargs)
        self.parser.add_argument(
            "--target-arch", type=normalize_target_arch, default=None,
            help="Target architecture (arm64/aarch64, x64/amd64/x86_64/x86).")
        self.parser.add_argument(
            "--ide", choices=["auto", "vs", "clion"], default="auto",
            help="IDE to launch (default: auto, i.e. VS IDE if installed, else CLion if installed).")
        self.parser.add_argument(
            "--clion-path", default=None,
            help="Path to the CLion launcher to use instead of PATH discovery "
                 "(implies --ide=clion).")

    def execute(self, args, pass_args, cwd):
        ide = args.get("ide", "auto")
        clion_path = args.get("clion_path", None)
        target_arch = args.get("target_arch", None)

        if clion_path:
            if ide == "vs":
                print_error("--clion-path cannot be combined with --ide=vs.")
                return 1
            ide = "clion"
            clion_bin = os.path.abspath(os.path.expanduser(clion_path))
            if not os.path.isfile(clion_bin):
                print_error(f"CLion launcher not found: {clion_bin}")
                return 1
        else:
            clion_bin = find_clion_binary()
        vs_ide = find_vs_ide() if sys.platform == "win32" and ide != "clion" else None
        if ide == "auto":
            if vs_ide:
                ide = "vs"
            elif clion_bin:
                ide = "clion"
            elif sys.platform == "win32" and not vs_version:
                print_error("Visual Studio is not installed.")
                return 1

        if ide == "clion":
            print("Preparing CLion...")
            if sys.platform == "win32" and not vs_version:
                print_warning("No Visual Studio or Build Tools installation found. "
                              "CLion needs their MSVC toolchain - install the Build "
                              "Tools via the Visual Studio Installer.")
            create_clion_workspace()
            toolchain_status = clion_toolchain_status()
            if toolchain_status == "stale":
                print_warning("CLion's Visual Studio toolchain points at a removed or incomplete "
                              "VS installation (e.g. uninstalled VS IDE or missing C++ workload). "
                              "In CLion: Settings > Build, Execution, Deployment > Toolchains > "
                              "remove the stale entry so it redetects the current install, "
                              "then reload.")
            elif toolchain_status == "missing":
                print_warning("CLion has no MSVC (Visual Studio) toolchain configured. In CLion: "
                              "Settings > Build, Execution, Deployment > Toolchains > "
                              "add (+) a Visual Studio toolchain, then reload.")
            clion_build_dir = get_build_dir(target_arch)
            if clion_build_dir != "build":
                print_warning(
                    f"--target-arch={target_arch} configures the "
                    f"'{clion_build_dir}' directory, but the generated CLion "
                    f"workspace profiles always use 'build'. CLion will not "
                    f"use this configuration unless you configure "
                    f"'{clion_build_dir}' as a profile manually.")
            print("\n- running cmake configure...")
            ret = run_cmake_configure(target_arch=target_arch)
            if ret:
                return ret
            if not clion_bin:
                print("CLion launcher not found on PATH (expected 'clion64' or 'clion').")
                print("Open the project root in CLion manually.")
                print("")
                return 0
            print("\n- launching CLion...")
            try:
                # Detached, so xb does not wait for the IDE to exit. A .cmd
                # launcher (e.g. JetBrains Toolbox) is run through cmd.exe by
                # CreateProcess itself.
                subprocess.Popen(
                    [clion_bin, self_path],
                    stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL, start_new_session=True,
                    creationflags=subprocess.DETACHED_PROCESS if sys.platform == "win32" else 0)
            except OSError as e:
                print_error(f"Failed to launch '{clion_bin}': {e}")
                print("Open the project root in CLion manually.")
                return 1
            print("If CLion does not open, open the project root manually.")
            print("")
            return 0

        if ide == "vs":
            if not vs_ide:
                print_error("Visual Studio IDE (devenv.exe) not found; Build Tools alone "
                            "have no IDE." + (" Use --ide=clion instead." if clion_bin else ""))
                return 1
            print("Launching Visual Studio...")
            # Visual Studio opens its own solution below, so the Ninja build
            # tree is left for the build command to configure.
            print("\n- launching devenv...")
            # Generate a VS .sln for IDE use (normal builds still use Ninja)
            is_native_arm64 = platform.machine() in ("ARM64", "aarch64")
            # Determine the effective target architecture
            if target_arch == "arm64":
                vs_arch = "ARM64"
            elif target_arch == "x64":
                vs_arch = "x64"
            elif is_native_arm64:
                vs_arch = "ARM64"
            else:
                vs_arch = "x64"

            is_cross = (vs_arch == "ARM64" and not is_native_arm64)
            vs_build_dir = os.path.join(get_build_dir(target_arch), "vs-" + vs_arch.lower())

            cmake_args = [
                "cmake",
                "-S", ".",
                "-B", vs_build_dir,
                "-A", vs_arch,
                "-DXENIA_BUILD_TESTS=ON",
            ]

            if is_cross:
                # Cross-compiling from x64 to ARM64: the IDE that opens the
                # solution must itself have the ARM64 C++ tools.
                vs_ide = find_vs_ide("Microsoft.VisualStudio.Component.VC.Tools.ARM64")
                if not vs_ide:
                    print_error(
                        "No Visual Studio IDE with ARM64 C++ build tools found.\n"
                        "  Install the 'MSVC ARM64/ARM64EC build tools' component\n"
                        "  via the Visual Studio Installer.")
                    return 1
            devenv_bin, ide_path, ide_version = vs_ide

            # Always pass the Visual Studio generator explicitly. Without -G,
            # CMake falls back to the CMAKE_GENERATOR environment variable
            # (commonly set to Ninja), which rejects -A and fails with
            # "Generator Ninja does not support platform specification".
            vs_generator, toolset = get_vs_generator(
                ide_path, ide_version, "ARM64" if is_cross else "x64")
            toolset_parts = [toolset] if toolset else []
            if is_cross:
                toolset_parts.append("host=x64")
                cmake_args.append("-DCMAKE_SYSTEM_PROCESSOR=ARM64")
            if toolset_parts:
                cmake_args += ["-T", ",".join(toolset_parts)]
            cmake_args += ["-G", vs_generator,
                           f"-DCMAKE_GENERATOR_INSTANCE={ide_path}"]

            ret = subprocess.call(cmake_args)
            # VS 2026+ generates .slnx, older versions generate .sln
            sln_path = os.path.join(vs_build_dir, "xenia.slnx")
            if not os.path.exists(sln_path):
                sln_path = os.path.join(vs_build_dir, "xenia.sln")
            if ret != 0 or not os.path.exists(sln_path):
                print_error(f"Failed to generate VS solution. Check cmake output above.")
                return 1
            print(f"Opening {sln_path} in Visual Studio...")
            try:
                # Detached, so xb does not wait for the IDE to exit.
                subprocess.Popen(
                    [devenv_bin, sln_path],
                    stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL,
                    creationflags=subprocess.DETACHED_PROCESS)
            except OSError as e:
                print_error(f"Failed to launch '{devenv_bin}': {e}")
                return 1
            print("")

            return 0

        # Fallback: no IDE detected (e.g. auto with Build Tools only, or Linux
        # without CLion).
        print("IDE not detected. CMakeLists.txt is in the project root.")
        print("\n- running cmake configure...")
        ret = run_cmake_configure(target_arch=target_arch)
        if ret:
            return ret
        print("")
        print("No supported IDE found. Open the project root in your IDE.")
        print("CMakeLists.txt and CMakePresets.json are in the project root.")
        print("")

        return 0


if __name__ == "__main__":
    main()
