#include "gui/app.h"

#include "gui/settings_form.h"
#include "gui/ui_common.h"

#include <algorithm>
#include <string>

namespace hail_hydra {
namespace gui {

void GuiApp::draw_settings_group(const std::string& group) {
  const auto keys = settings_group_keys(group);
  const std::string title = settings_group_title(group);
  const std::string child_id = "settings_group_" + group;
  const std::string table_id = "settings_table_" + group;
  group_begin(child_id.c_str(), title.c_str(),
              ImVec2(0.0f, group_height(static_cast<int>(keys.size()), 8.0f)));
  if (keys.empty()) {
    group_end();
    return;
  }
  const float label_w = std::max(110.0f, ImGui::GetContentRegionAvail().x * 0.56f);
  const float gap = ImGui::GetStyle().ItemSpacing.x;
  if (ImGui::BeginTable(table_id.c_str(), 2,
                        ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_SizingFixedFit)) {
    ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed, label_w);
    ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
    for (const auto& key : keys) {
      const SettingSpec* spec = setting_spec_by_key(key);
      if (spec == nullptr) continue;
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(spec->label.c_str());
      ImGui::TableNextColumn();
      std::string& value = core_->setting_values()[key];
      if (key == "package") {
        const std::string scan_label = core_->scan_busy() ? "กำลังสแกน..." : "สแกน";
        const float btn_w = ui::button_width(scan_label.c_str());
        const float input_w = std::max(60.0f, ImGui::GetContentRegionAvail().x - btn_w - gap);
        ImGui::SetNextItemWidth(input_w);
        ui::input_text_string("##package", &value);
        ImGui::SameLine();
        ImGui::BeginDisabled(!core_->scan_packages_enabled());
        if (ImGui::Button((scan_label + "##package_scan").c_str())) {
          core_->on_scan_packages(dialogs_);
        }
        ImGui::EndDisabled();
      } else {
        ImGui::SetNextItemWidth(-1.0f);
        ui::input_text_string(("##" + key).c_str(), &value);
      }
    }
    ImGui::EndTable();
  }
  group_end();
}

void GuiApp::draw_settings() {
  const ImGuiStyle& st = ImGui::GetStyle();
  const float gap = st.ItemSpacing.x;
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const float bar_h = ImGui::GetFrameHeight() + st.ItemSpacing.y * 2.0f + 4.0f;
  const float content_h = std::max(120.0f, avail.y - bar_h);
  const float col_w = std::max(220.0f, (avail.x - gap) * 0.5f);

  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(2.0f, 2.0f));
  ImGui::BeginChild("settings_left", ImVec2(col_w, content_h), ImGuiChildFlags_None,
                    ImGuiWindowFlags_None);
  ImGui::PopStyleVar();
  for (const auto& group : settings_left_groups()) {
    draw_settings_group(group);
    ImGui::Spacing();
  }
  ImGui::EndChild();

  ImGui::SameLine();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(2.0f, 2.0f));
  ImGui::BeginChild("settings_right", ImVec2(0.0f, content_h), ImGuiChildFlags_None,
                    ImGuiWindowFlags_None);
  ImGui::PopStyleVar();
  for (const auto& group : settings_right_groups()) {
    draw_settings_group(group);
    ImGui::Spacing();
  }
  ImGui::EndChild();

  ImGui::Spacing();
  ImGui::BeginDisabled(!core_->settings_save_enabled());
  if (ImGui::Button("บันทึกการตั้งค่า")) core_->on_settings_save(dialogs_);
  ImGui::SameLine();
  if (ImGui::Button("ค่าเริ่มต้น")) core_->on_settings_reset(dialogs_);
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::PushStyleColor(ImGuiCol_Text, ui::vec4(ui::kTextDim));
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(core_->settings_status().c_str());
  ImGui::PopStyleColor();
  draw_package_scan_modal();
}

void GuiApp::draw_package_scan_modal() {
  if (core_->scan_result_ready()) {
    core_->consume_scan_result();
    package_scan_filter_[0] = '\0';
    ImGui::OpenPopup("##package_scan_modal");
  }
  const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
  ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.4f));
  if (!ImGui::BeginPopupModal("##package_scan_modal", nullptr,
                              ImGuiWindowFlags_AlwaysAutoResize)) {
    return;
  }
  const PackageScanResult& result = core_->scan_result();
  ImGui::TextUnformatted("เลือก Package เกมจากเครื่องนี้");
  ImGui::TextColored(ui::vec4(ui::kTextDim), "พบ %d รายการ (เฉพาะ third-party)",
                     static_cast<int>(result.packages.size()));
  ImGui::Spacing();
  ImGui::SetNextItemWidth(480.0f);
  ImGui::InputTextWithHint("##package_scan_filter", "ค้นหา package...",
                           package_scan_filter_, sizeof(package_scan_filter_));
  ImGui::Spacing();

  bool picked = false;
  std::string chosen;
  const bool has_third_party_foreground =
      !result.foreground.empty() &&
      std::find(result.packages.begin(), result.packages.end(), result.foreground) !=
          result.packages.end();
  if (has_third_party_foreground) {
    const std::string label = "ใช้ตัวที่กำลังเปิดอยู่: " + result.foreground;
    if (ImGui::Button((label + "##package_scan_fg").c_str())) {
      chosen = result.foreground;
      picked = true;
    }
    ImGui::Spacing();
  }

  ImGui::PushStyleColor(ImGuiCol_ChildBg, ui::vec4(ui::kSurfaceDark));
  ImGui::PushStyleColor(ImGuiCol_Border, ui::vec4(ui::kBorder));
  ImGui::BeginChild("##package_scan_list", ImVec2(480.0f, 260.0f), ImGuiChildFlags_Borders,
                    ImGuiWindowFlags_None);
  const std::string current = core_->setting_values()["package"];
  const auto candidates =
      package_scan_candidates(result.packages, current, result.foreground, package_scan_filter_);
  if (candidates.empty()) {
    ImGui::TextColored(ui::vec4(ui::kTextDim), "ไม่พบ package ที่ตรงกับคำค้นหา");
  }
  for (const auto& candidate : candidates) {
    std::string label = candidate.name;
    if (candidate.is_foreground) label += "  (กำลังเปิดอยู่)";
    if (candidate.is_current) label += "  (ปัจจุบัน)";
    if (ImGui::Selectable(label.c_str(), candidate.is_current)) {
      chosen = candidate.name;
      picked = true;
    }
  }
  ImGui::EndChild();
  ImGui::PopStyleColor(2);

  ImGui::Spacing();
  if (picked) {
    core_->setting_values()["package"] = chosen;
    ImGui::CloseCurrentPopup();
  } else if (ImGui::Button("ปิด", ImVec2(100.0f, 0.0f)) ||
             ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

}  // namespace gui
}  // namespace hail_hydra
