#include "gui/app.h"

#include "gui/ui_common.h"

#include <algorithm>
#include <cstdio>

namespace hail_hydra {
namespace gui {

void GuiApp::draw_tools() {
  const ImGuiStyle& st = ImGui::GetStyle();
  const float gap = st.ItemSpacing.x;
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const bool tools_on = core_->tool_buttons_enabled();

  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(2.0f, 2.0f));
  ImGui::BeginChild("tools_left", ImVec2(0.0f, avail.y), ImGuiChildFlags_None,
                    ImGuiWindowFlags_None);
  ImGui::PopStyleVar();
  {
    // ---- ตรวจสอบ / เปิดโปรแกรม
    group_begin("tools_box1", "ตรวจสอบ / เปิดโปรแกรม", ImVec2(0.0f, group_height(2, 4.0f)));
    const float half = (ImGui::GetContentRegionAvail().x - gap) * 0.5f;
    ImGui::BeginDisabled(!tools_on);
    if (ImGui::Button("ตรวจสอบระบบ", ImVec2(half, 0.0f))) core_->on_tool_info(dialogs_);
    ImGui::SameLine();
    if (ImGui::Button("เปิด MuMu", ImVec2(half, 0.0f))) core_->on_tool_launch(dialogs_);
    if (ImGui::Button("เปิดเกม", ImVec2(half, 0.0f))) core_->on_tool_start_game(dialogs_);
    ImGui::SameLine();
    if (ImGui::Button("แคปหน้าจอ", ImVec2(half, 0.0f))) core_->on_tool_screenshot(dialogs_);
    ImGui::EndDisabled();
    group_end();

    ImGui::Spacing();
    // ---- ไฟล์และสถานะ
    group_begin("tools_box2", "ไฟล์และสถานะ", ImVec2(0.0f, group_height(2, 4.0f)));
    const float half2 = (ImGui::GetContentRegionAvail().x - gap) * 0.5f;
    if (ImGui::Button("เปิดโฟลเดอร์ screenshots", ImVec2(half2, 0.0f))) {
      core_->on_tool_open_screenshots(dialogs_);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!tools_on);
    if (ImGui::Button("ล้าง screenshots", ImVec2(half2, 0.0f))) {
      core_->on_tool_clean_screenshots(dialogs_);
    }
    if (ImGui::Button("รีเซ็ตสถานะ (state.json)", ImVec2(-1.0f, 0.0f))) {
      core_->on_tool_reset_state(dialogs_);
    }
    ImGui::EndDisabled();
    group_end();

    ImGui::Spacing();
    draw_update_tools();

    ImGui::Spacing();
    // ---- สลับบัญชี (manual)
    group_begin("tools_box3", "สลับบัญชี (manual)", ImVec2(0.0f, group_height(2, 16.0f)));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("บัญชีเป้าหมาย:");
    ImGui::SameLine();
    const float switch_btn_w = ui::button_width("เริ่มสลับบัญชี");
    draw_switch_combo("##tools_switch_combo",
                      std::max(80.0f, ImGui::GetContentRegionAvail().x - switch_btn_w - gap));
    ImGui::SameLine();
    ImGui::BeginDisabled(!tools_on);
    if (ImGui::Button("เริ่มสลับบัญชี")) core_->on_tool_switch_account(dialogs_);
    ImGui::EndDisabled();
    ImGui::PushStyleColor(ImGuiCol_Text, ui::vec4(ui::kTextDim));
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(
        "ต้องหยุดบอทก่อน • บอทจะ login บัญชีที่เลือกแล้วรัน quest ต่อ "
        "(ข้ามบัญชีที่ทำเสร็จแล้วใน state)");
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    group_end();

    ImGui::Spacing();
    group_begin("tools_result_group", "ผลลัพธ์",
                ImVec2(0.0f, std::max(90.0f, ImGui::GetContentRegionAvail().y)));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ui::vec4(ui::kSurfaceDark));
    ImGui::PushStyleColor(ImGuiCol_Border, ui::vec4(ui::kBorder));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f, 4.0f));
    ImGui::BeginChild("##tool_result", ImVec2(0.0f, std::max(40.0f, ImGui::GetContentRegionAvail().y)),
                      ImGuiChildFlags_Borders, ImGuiWindowFlags_None);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(core_->tool_result().c_str());
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
    group_end();
  }
  ImGui::EndChild();
}

void GuiApp::draw_update_tools() {
  if (!updater_) return;
  const UpdateSnapshot us = updater_->snapshot();
  const ImGuiStyle& st = ImGui::GetStyle();
  const float gap = st.ItemSpacing.x;
  group_begin("tools_update", "อัปเดตโปรแกรม", ImVec2(0.0f, group_height(6, 24.0f)));

  std::string version_line = "เวอร์ชันปัจจุบัน: v" + us.current_version;
  if (!us.latest_version.empty() &&
      (us.phase == UpdatePhase::Available || us.phase == UpdatePhase::Ready ||
       us.phase == UpdatePhase::UpToDate)) {
    version_line += "  •  ล่าสุด: v" + us.latest_version;
  }
  ImGui::TextUnformatted(version_line.c_str());

  ImGui::PushStyleColor(ImGuiCol_Text, ui::vec4(ui::kTextDim));
  ImGui::PushTextWrapPos(0.0f);
  const std::string status =
      us.message.empty() ? "ตรวจสอบเวอร์ชันใหม่จาก GitHub Releases (ต้องต่ออินเทอร์เน็ต)" : us.message;
  ImGui::TextUnformatted(status.c_str());
  ImGui::PopTextWrapPos();
  ImGui::PopStyleColor();

  if (us.phase == UpdatePhase::Downloading) {
    char overlay[32] = {};
    std::snprintf(overlay, sizeof(overlay), "%d%%", static_cast<int>(us.progress * 100.0 + 0.5));
    ImGui::ProgressBar(static_cast<float>(us.progress), ImVec2(-1.0f, 0.0f), overlay);
  }

  const bool can_action = us.can_update && !update_apply_started_;
  const bool check_enabled =
      can_action && (us.phase == UpdatePhase::Idle || us.phase == UpdatePhase::UpToDate ||
                     us.phase == UpdatePhase::Failed);
  bool has_action = false;
  std::string action_label;
  if (can_action) {
    if (us.phase == UpdatePhase::Available) {
      has_action = true;
      action_label = "อัปเดตเป็น v" + us.latest_version;
    } else if (us.phase == UpdatePhase::Ready) {
      has_action = true;
      action_label = "ติดตั้งอัปเดตเลย";
    } else if (us.phase == UpdatePhase::Failed && us.has_manifest) {
      has_action = true;
      action_label = "ลองอัปเดตอีกครั้ง";
    }
  }

  const std::string check_label =
      us.phase == UpdatePhase::Checking ? "กำลังตรวจสอบ..." : "ตรวจสอบอัปเดต";
  const float half = has_action ? (ImGui::GetContentRegionAvail().x - gap) * 0.5f : -1.0f;
  ImGui::BeginDisabled(!check_enabled);
  if (ImGui::Button(check_label.c_str(), ImVec2(half, 0.0f))) check_update_manual();
  ImGui::EndDisabled();
  if (has_action) {
    ImGui::SameLine();
    const bool highlight = true;
    const char* bg = highlight ? "#b35c12" : ui::kBtnBg;
    const char* hover = highlight ? "#d9772a" : ui::kBtnActive;
    const char* active = highlight ? "#a3520f" : ui::kBtnPressed;
    if (colored_button(action_label.c_str(), ImVec2(half, 0.0f), true, bg, hover, active,
                       ui::kBtnBg, "#ffffff")) {
      handle_update_click();
    }
  }
  ImGui::PushStyleColor(ImGuiCol_Text, ui::vec4(ui::kTextDim));
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextUnformatted(
      "อัปเดตจะเก็บ config.json, บัญชี, state, log และรูปไว้ครบ "
      "และสำรองไฟล์เดิมไว้ก่อนเปลี่ยนเวอร์ชัน");
  ImGui::PopTextWrapPos();
  ImGui::PopStyleColor();
  group_end();
}

}  // namespace gui
}  // namespace hail_hydra
