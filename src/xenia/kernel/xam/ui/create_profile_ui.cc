/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2025 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/kernel/xam/ui/create_profile_ui.h"

#include <algorithm>

#include "xenia/emulator.h"

namespace xe {
namespace kernel {
namespace xam {
namespace ui {

void CreateProfileUI::OnDraw(ImGuiIO& io) {
  if (!create_profile_args_.dialog_open) {
    ImGui::OpenPopup("Create Profile");
    create_profile_args_.dialog_open = true;
  }

  if (!xeDrawCreateProfile(imgui_drawer(), emulator_, create_profile_args_)) {
    Close();
  }
}

void CreateProfileFromArgs(Emulator* emulator, CreateProfileUIArgs& args) {
  auto profile_manager =
      emulator->kernel_state()->xam_state()->profile_manager();

  // The first profile is signed in automatically.
  const bool autologin = profile_manager->GetAccountCount() == 0;

  if (!profile_manager->CreateProfile(std::string(args.gamertag), autologin,
                                      args.migration)) {
    return;
  }

  if (args.migration) {
    emulator->DataMigration(0xB13EBABEBABEBABE);
  }
}

bool xeDrawCreateProfile(xe::ui::ImGuiDrawer* imgui_drawer, Emulator* emulator,
                         CreateProfileUIArgs& args) {
  auto profile_manager =
      emulator->kernel_state()->xam_state()->profile_manager();

  if (!ImGui::BeginPopupModal("Create Profile", &args.dialog_open,
                              ImGuiWindowFlags_NoCollapse |
                                  ImGuiWindowFlags_AlwaysAutoResize |
                                  ImGuiWindowFlags_HorizontalScrollbar)) {
    return false;
  }

  if (ImGui::IsWindowAppearing()) {
    ImGui::SetKeyboardFocusHere();
  }

  ImGui::TextUnformatted("Gamertag:");

  const bool enter_pressed =
      ImGui::InputText("##Gamertag", args.gamertag, sizeof(args.gamertag),
                       ImGuiInputTextFlags_EnterReturnsTrue);

  if (ImGui::IsItemEdited() || enter_pressed) {
    args.valid_gamertag =
        profile_manager->IsGamertagValid(std::string(args.gamertag));
  }

  ImGui::BeginDisabled(!args.valid_gamertag);
  const bool create_pressed =
      ImGui::Button("Create") || (enter_pressed && args.valid_gamertag);
  ImGui::EndDisabled();
  ImGui::SameLine();
  const bool cancel_pressed = ImGui::Button("Cancel");

  if (create_pressed) {
    CreateProfileFromArgs(emulator, args);
  }

  if (create_pressed || cancel_pressed) {
    std::ranges::fill(args.gamertag, '\0');
    args.valid_gamertag = false;
    ImGui::CloseCurrentPopup();
  }

  ImGui::EndPopup();

  return true;
}

}  // namespace ui
}  // namespace xam
}  // namespace kernel
}  // namespace xe
