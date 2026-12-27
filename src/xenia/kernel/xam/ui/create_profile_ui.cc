/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2025 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/base/locale.h"
#include "xenia/kernel/xam/ui/create_profile_ui.h"

#include <algorithm>

#include "xenia/emulator.h"

namespace xe {
namespace kernel {
namespace xam {
namespace ui {

void CreateProfileUI::OnDraw(ImGuiIO& io) {
  if (!create_profile_args_.dialog_open) {
    ImGui::OpenPopup(XE_LOCALIZE("Create Profile").c_str());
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

  if (!ImGui::BeginPopupModal(XE_LOCALIZE("Create Profile").c_str(), &args.dialog_open,
                              ImGuiWindowFlags_NoCollapse |
                                  ImGuiWindowFlags_AlwaysAutoResize |
                                  ImGuiWindowFlags_HorizontalScrollbar)) {
    return false;
  }

  if (ImGui::IsWindowAppearing()) {
    ImGui::SetKeyboardFocusHere();
  }

  const ImGuiStyle& style = ImGui::GetStyle();
  const float content_width = std::max(260.0f, ImGui::GetFontSize() * 16.0f);
  const ImVec2 half_width_button =
      ImVec2((content_width - style.ItemSpacing.x) * 0.5f, 0.0f);

  ImGui::TextUnformatted(XE_LOCALIZE("Gamertag:").c_str());

  ImGui::SetNextItemWidth(content_width);
  const bool enter_pressed = ImGui::InputTextWithHint(
      "##Gamertag", "Enter a gamertag", args.gamertag, sizeof(args.gamertag),
      ImGuiInputTextFlags_EnterReturnsTrue);

  if (ImGui::IsItemEdited() || enter_pressed) {
    args.valid_gamertag =
        profile_manager->IsGamertagValid(std::string(args.gamertag));
  }

  const bool show_error = args.gamertag[0] != '\0' && !args.valid_gamertag;
  const ImVec4 hint_color = show_error ? ImVec4(1.0f, 0.45f, 0.4f, 1.0f)
                                       : style.Colors[ImGuiCol_TextDisabled];

  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + content_width);
  ImGui::TextColored(hint_color, "%s",
                     "Up to 15 letters, numbers and single spaces, "
                     "starting with a letter.");
  ImGui::PopTextWrapPos();

  ImGui::Spacing();

  ImGui::BeginDisabled(!args.valid_gamertag);
  const bool create_pressed = ImGui::Button(XE_LOCALIZE("Create").c_str(), half_width_button) ||
                              (enter_pressed && args.valid_gamertag);
  ImGui::EndDisabled();
  ImGui::SameLine();
  const bool cancel_pressed = ImGui::Button(XE_LOCALIZE("Cancel").c_str(), half_width_button);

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
