/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2024 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_KERNEL_XAM_XAM_STATE_H_
#define XENIA_KERNEL_XAM_XAM_STATE_H_

#include <memory>

#include "xenia/kernel/xam/achievement_manager.h"
#include "xenia/kernel/xam/app_manager.h"
#include "xenia/kernel/xam/content_manager.h"
#include "xenia/kernel/xam/profile_manager.h"
#include "xenia/kernel/xam/ui_input_filter.h"
#include "xenia/kernel/xam/user_tracker.h"
#include "xenia/kernel/xam/xam.h"

namespace xe {
class Emulator;
};

namespace xe {
namespace kernel {
class KernelState;
namespace test {
class KernelStateTest;
}  // namespace test
}  // namespace kernel
}  // namespace xe

namespace xe {
namespace kernel {
namespace xam {

struct XONLINE_SCHEMA_DATA {
  xe::be<uint32_t> schema_ptr;
  xe::be<uint32_t> schema_size;
};
static_assert_size(XONLINE_SCHEMA_DATA, 0x8);

class XamState {
 public:
  XamState(Emulator* emulator, KernelState* kernel_state);
  ~XamState() = default;

  AppManager* app_manager() const { return app_manager_.get(); }
  ContentManager* content_manager() const { return content_manager_.get(); }
  AchievementManager* achievement_manager() const {
    return achievement_manager_.get();
  }
  ProfileManager* profile_manager() const { return profile_manager_.get(); }

  UserTracker* user_tracker() const { return user_tracker_.get(); }
  SpaInfo* spa_info() const { return spa_info_.get(); }

  UserProfile* GetUserProfile(uint32_t user_index) const;
  UserProfile* GetUserProfile(uint64_t xuid) const;
  UserProfile* GetUserProfileLive(uint64_t xuid) const;

  bool IsUserSignedIn(uint32_t user_index) const;
  bool IsUserSignedIn(uint64_t xuid) const;

  void LoadSpaInfo(const SpaInfo* info);

  void SetContentRegisterCallback(uint32_t callback);

  bool IsUIActive() const { return ui_active_.load(); }
  void SetUIActive(bool active);

  UIInputFilter& ui_input_filter() { return ui_input_filter_; }

  uint32_t GetOnlineSchemaAddress() const { return online_schema_data_address; }

  uint32_t GetLanguageFallbackAddress(uint32_t index) const {
    return language_fallback_address_[index];
  }

  uint32_t GetLanguageTypefacePatch(uint32_t language) const;

  uint32_t GetIptvNameAddress() const { return iptv_name_address_; }

  X_DASH_APP_INFO dash_app_info_ = {};
  uint32_t dash_backstack_nodes_count_ = 0;
  X_DASH_BACKSTACK_DATA dash_backstack_data_[2] = {};
  uint32_t content_register_callback = 0;

 private:
  // Kernel tests: only the UI state and its input filter. The managers and
  // the guest data are not created; they need an Emulator.
  explicit XamState(KernelState* kernel_state) : kernel_state_(kernel_state) {}
  friend class test::KernelStateTest;

  void LoadOnlineSchema();
  void LoadLanguageLocaleFallback();
  void LoadLanguageTypefacePatch();
  void LoadIptvServiceName();

  KernelState* kernel_state_;

  std::unique_ptr<AppManager> app_manager_;
  std::unique_ptr<ContentManager> content_manager_;
  std::unique_ptr<UserTracker> user_tracker_;
  std::unique_ptr<AchievementManager> achievement_manager_;
  std::unique_ptr<ProfileManager> profile_manager_;

  std::unique_ptr<SpaInfo> spa_info_;

  std::atomic<bool> ui_active_ = false;
  UIInputFilter ui_input_filter_;

  // Custom XAM stuff
  uint32_t online_schema_data_address{};
  std::array<uint32_t, 0x12> language_fallback_address_{};
  std::array<uint32_t, 0x7> language_type_face_patch_{};
  uint32_t iptv_name_address_{};
};

}  // namespace xam
}  // namespace kernel
}  // namespace xe

#endif
