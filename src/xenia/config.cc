/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2020 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "config.h"

#include <chrono>
#include <condition_variable>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <thread>

#include "third_party/fmt/include/fmt/format.h"
#include "xenia/base/assert.h"
#include "xenia/base/cvar.h"
#include "xenia/base/filesystem.h"
#include "xenia/base/logging.h"
#include "xenia/base/string.h"
#include "xenia/base/string_buffer.h"
#include "xenia/base/system.h"
#include "xenia/base/threading.h"

toml::parse_result ParseFile(const std::filesystem::path& filename) {
  return toml::parse_file(xe::path_to_utf8(filename));
}

CmdVar(config, "", "Specifies the target config to load.");

DEFINE_uint32(
    defaults_date, 0,
    "Do not modify - internal version of the default values in the config, for "
    "seamless updates if default value of any option is changed.",
    "Config");

namespace config {
std::string config_name = "xenia-canary.config.toml";
std::filesystem::path config_folder;
std::filesystem::path config_path;
std::string game_config_suffix = ".config.toml";

constexpr std::chrono::seconds kSaveDelay(1);
constexpr std::chrono::seconds kRetryDelay(5);

struct SaveState {
  std::mutex mutex;
  std::string file_contents;
  std::map<std::string, std::string> saved_values;

  std::mutex request_mutex;
  std::condition_variable request;
  bool is_requested = false;
  bool is_stopping = false;
  std::thread thread;
};

// Never destroyed, the thread may still be running when the process exits.
static SaveState& save_state = *new SaveState();

bool sortCvar(cvar::IConfigVar* a, cvar::IConfigVar* b) {
  if (a->category() < b->category()) {
    return true;
  }
  if (a->category() > b->category()) {
    return false;
  }
  if (a->name() < b->name()) {
    return true;
  }
  return false;
}

toml::parse_result ParseConfig(const std::filesystem::path& config_path) {
  try {
    return ParseFile(config_path);
  } catch (toml::parse_error& e) {
    xe::FatalError(fmt::format("Failed to parse config file '{}':\n\n{}",
                               config_path, e.what()));
    return toml::parse_result();
  }
}

void PrintConfigToLog(const std::filesystem::path& file_path) {
  std::ifstream file(file_path);
  if (!file.is_open()) {
    return;
  }

  std::string config_dump = "----------- CONFIG DUMP -----------\n";
  std::string config_line = "";
  while (std::getline(file, config_line)) {
    if (config_line.empty()) {
      continue;
    }

    // Find place where comment begins and cut that part.
    const size_t comment_mark_position = config_line.find_first_of("#");
    if (comment_mark_position != std::string::npos) {
      config_line.erase(comment_mark_position, config_line.length());
    }

    // Check if remaining part of line is empty.
    if (std::ranges::all_of(std::as_const(config_line), isspace)) {
      continue;
    }
    // Check if line is a category mark. If it is add new line on start for
    // improved visibility.
    const bool category_mark = config_line.at(0) == '[';
    config_dump += (category_mark ? "\n" : "") + config_line + "\n";
  }
  config_dump += "----------- END OF CONFIG DUMP ----";
  XELOGI("{}", config_dump);

  file.close();
}

static std::optional<std::string> ReadText(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);

  if (!file) {
    return std::nullopt;
  }

  return std::string(std::istreambuf_iterator<char>(file), {});
}

void ReadConfig(const std::filesystem::path& file_path,
                bool update_if_no_version_stored) {
  if (!cvar::ConfigVars) {
    return;
  }

  const auto config = ParseConfig(file_path);

  PrintConfigToLog(file_path);

  // Loading an actual global config file that exists - if there's no
  // defaults_date in it, it's very old (before updating was added at all, thus
  // all defaults need to be updated).
  auto defaults_date_cvar =
      dynamic_cast<cvar::ConfigVar<uint32_t>*>(cv::cv_defaults_date);
  assert_not_null(defaults_date_cvar);
  defaults_date_cvar->SetConfigValue(0);
  for (auto& it : *cvar::ConfigVars) {
    auto config_var = static_cast<cvar::IConfigVar*>(it.second);
    toml::path config_key =
        toml::path(config_var->category() + "." + config_var->name());

    const auto config_key_node = config.at_path(config_key);
    if (config_key_node) {
      config_var->LoadConfigValue(config_key_node.node());
    }

    save_state.saved_values[config_var->name()] = config_var->config_value();
  }

  save_state.file_contents = ReadText(file_path).value_or("");

  uint32_t config_defaults_date = defaults_date_cvar->GetTypedConfigValue();
  if (update_if_no_version_stored || config_defaults_date) {
    cvar::IConfigVarUpdate::ApplyUpdates(config_defaults_date);
  }

  // Check for type mismatch warnings
  if (cvar::config_type_mismatch_warnings &&
      !cvar::config_type_mismatch_warnings->empty()) {
    std::string warning_message =
        "The following config values had invalid types and have been reset to "
        "defaults:\n\n";
    for (const auto& name : *cvar::config_type_mismatch_warnings) {
      warning_message += "  - " + name + "\n";
    }
    warning_message +=
        "\nPlease check your config file. The config will be saved with the "
        "correct types.";

    xe::ShowSimpleMessageBox(xe::SimpleMessageBoxType::Warning,
                             warning_message);

    // Clear warnings
    cvar::config_type_mismatch_warnings->clear();
  }

  XELOGI("Loaded config: {}", file_path);
}

void ReadGameConfig(const std::filesystem::path& file_path) {
  if (!cvar::ConfigVars) {
    return;
  }
  const auto config = ParseConfig(file_path);
  for (auto& it : *cvar::ConfigVars) {
    auto config_var = static_cast<cvar::IConfigVar*>(it.second);
    toml::path config_key =
        toml::path(config_var->category() + "." + config_var->name());

    const auto config_key_node = config.at_path(config_key);
    if (config_key_node) {
      config_var->LoadGameConfigValue(config_key_node.node());
    }
  }
  XELOGI("Loaded game config: {}", file_path);
}

static bool LoadFileEdits() {
  std::error_code error;

  if (!std::filesystem::exists(config_path, error)) {
    save_state.file_contents.clear();
    return !error;
  }

  const auto contents = ReadText(config_path);

  if (!contents) {
    XELOGE("Config not saved, failed to read '{}'", config_path);
    return false;
  }

  if (*contents == save_state.file_contents) {
    return true;
  }

  toml::parse_result config;

  try {
    config = toml::parse(*contents);
  } catch (const toml::parse_error& e) {
    XELOGE("Config not saved, '{}' was edited and has an error: {}",
           config_path, e.what());
    return false;
  }

  for (auto& [name, saved_value] : save_state.saved_values) {
    cvar::IConfigVar* config_var = cvar::ConfigVars->at(name);
    const auto node =
        config.at_path(toml::path(config_var->category() + "." + name));

    if (node) {
      config_var->LoadConfigEdit(node.node(), saved_value);
    }
  }

  save_state.file_contents = *contents;
  return true;
}

static bool ReplaceConfigFile(const std::string_view contents) {
  std::error_code error;
  std::filesystem::path target =
      std::filesystem::weakly_canonical(config_path, error);

  if (error) {
    target = config_path;
  }

  std::filesystem::path temporary = target;
  temporary += ".tmp";

  std::ofstream file(temporary, std::ios::binary);
  file << contents;
  file.close();

  if (file) {
    std::filesystem::rename(temporary, target, error);

    if (!error) {
      return true;
    }
  }

  XELOGE("Failed to write '{}'. {}", target, error ? error.message() : "");
  std::filesystem::remove(temporary, error);
  return false;
}

bool SaveConfig() {
  if (config_path.empty() || !cvar::ConfigVars) {
    return true;
  }

  std::lock_guard lock(save_state.mutex);

  if (!LoadFileEdits()) {
    return false;
  }

  // All cvar defaults have been updated on loading - store the current date.
  auto defaults_date_cvar =
      dynamic_cast<cvar::ConfigVar<uint32_t>*>(cv::cv_defaults_date);
  assert_not_null(defaults_date_cvar);
  defaults_date_cvar->SetConfigValue(
      cvar::IConfigVarUpdate::GetLastUpdateDate());

  std::vector<cvar::IConfigVar*> vars;
  for (const auto& s : *cvar::ConfigVars) {
    vars.push_back(s.second);
  }
  std::ranges::sort(vars, [](auto a, auto b) {
    if (a->category() < b->category()) {
      return true;
    }
    if (a->category() > b->category()) {
      return false;
    }
    if (a->name() < b->name()) {
      return true;
    }
    return false;
  });

  // we use our own write logic because cpptoml doesn't
  // allow us to specify comments :(
  std::map<std::string, std::string> saved_values;
  std::string last_category;
  bool last_multiline_description = false;
  xe::StringBuffer sb;
  for (auto config_var : vars) {
    if (config_var->is_transient()) {
      continue;
    }

    if (last_category != config_var->category()) {
      if (!last_category.empty()) {
        sb.Append('\n', 2);
      }
      last_category = config_var->category();
      last_multiline_description = false;
      sb.AppendFormat("[{}]\n", last_category);
    } else if (last_multiline_description) {
      last_multiline_description = false;
      sb.Append('\n');
    }

    const std::string value = config_var->config_value();
    saved_values[config_var->name()] = value;
    size_t line_count;
    if (xe::utf8::find_any_of(value, "\n") == std::string_view::npos) {
      auto line = fmt::format("{} = {}", config_var->name(), value);
      sb.Append(line);
      line_count = xe::utf8::count(line);
    } else {
      auto lines = xe::utf8::split(value, "\n");
      auto first = lines.cbegin();
      sb.AppendFormat("{} = {}\n", config_var->name(), *first);
      auto last = std::prev(lines.cend());
      for (auto it = std::next(first); it != last; ++it) {
        sb.Append(*it);
        sb.Append('\n');
      }
      sb.Append(*last);
      line_count = xe::utf8::count(*last);
    }

    constexpr size_t value_alignment = 50;
    const auto& description = config_var->description();
    if (!description.empty()) {
      if (line_count < value_alignment) {
        sb.Append(' ', value_alignment - line_count);
      }
      if (xe::utf8::find_any_of(description, "\n") == std::string_view::npos) {
        sb.AppendFormat("\t# {}\n", config_var->description());
      } else {
        auto lines = xe::utf8::split(description, "\n");
        auto first = lines.cbegin();
        sb.Append("\t# ");
        sb.Append(*first);
        sb.Append('\n');
        for (auto it = std::next(first); it != lines.cend(); ++it) {
          sb.Append(' ', value_alignment);
          sb.Append("\t# ");
          sb.Append(*it);
          sb.Append('\n');
        }
        last_multiline_description = true;
      }
    }
  }

  // save the config file
  xe::filesystem::CreateParentFolder(config_path);

  const std::string contents(sb.buffer(), sb.length());

  if (contents != save_state.file_contents && !ReplaceConfigFile(contents)) {
    return false;
  }

  save_state.file_contents = contents;
  save_state.saved_values = std::move(saved_values);
  return true;
}

static void SaveThreadMain() {
  xe::threading::set_name("Config");

  const auto has_request = []() {
    return save_state.is_requested || save_state.is_stopping;
  };

  std::unique_lock lock(save_state.request_mutex);

  while (true) {
    save_state.request.wait(lock, has_request);

    while (save_state.is_requested && !save_state.is_stopping) {
      save_state.is_requested = false;
      save_state.request.wait_for(lock, kSaveDelay, has_request);
    }

    if (save_state.is_stopping) {
      return;
    }

    lock.unlock();
    const bool is_saved = SaveConfig();
    lock.lock();

    if (!is_saved) {
      save_state.is_requested = true;
      save_state.request.wait_for(lock, kRetryDelay,
                                  []() { return save_state.is_stopping; });
    }
  }
}

static void RequestSave() {
  {
    std::lock_guard lock(save_state.request_mutex);
    save_state.is_requested = true;
  }

  save_state.request.notify_one();
}

void StartSaving() {
  save_state.thread = std::thread(SaveThreadMain);
  cvar::on_config_changed = RequestSave;
}

void StopSaving() {
  if (save_state.thread.joinable()) {
    {
      std::lock_guard lock(save_state.request_mutex);
      save_state.is_stopping = true;
    }

    save_state.request.notify_one();
    save_state.thread.join();
  }

  SaveConfig();
}

void SetupConfig(const std::filesystem::path& config_folder) {
  config::config_folder = config_folder;
  // check if the user specified a specific config to load
  if (!cvars::config.empty()) {
    config_path = xe::to_path(cvars::config);
    if (std::filesystem::exists(config_path)) {
      // An external config file may contain only explicit overrides - in this
      // case, it will likely not contain the defaults version; don't update
      // from the version 0 in this case. Or, it may be a full config - in this
      // case, if it's recent enough (created at least in 2021), it will contain
      // the version number - updates the defaults in it.
      ReadConfig(config_path, false);
      return;
    }
  }
  // if the user specified a --config argument, but the file doesn't exist,
  // let's also load the default config
  if (!config_folder.empty()) {
    config_path = config_folder / config_name;
    if (std::filesystem::exists(config_path)) {
      ReadConfig(config_path, true);
    }
    // Re-save the loaded config to present the most up-to-date list of
    // parameters to the user, if new options were added, descriptions were
    // updated, or default values were changed.
    SaveConfig();
  }
}

void LoadGameConfig(const std::string_view title_id) {
  const auto game_config_folder = config_folder / "config";
  const auto game_config_path =
      game_config_folder / (std::string(title_id) + game_config_suffix);
  if (std::filesystem::exists(game_config_path)) {
    ReadGameConfig(game_config_path);
  }
}

void ResetGameConfig() {
  if (!cvar::ConfigVars) {
    return;
  }

  for (const auto& it : *cvar::ConfigVars) {
    it.second->ResetGameConfigValue();
  }
}

}  // namespace config
