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
      ImGui::SetNextItemWidth(-1.0f);
      std::string& value = core_->setting_values()[key];
      ui::input_text_string(("##" + key).c_str(), &value);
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
}

}  // namespace gui
}  // namespace hail_hydra
