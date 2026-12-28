#include "gui/app.h"

#include "gui/ui_common.h"

#include <algorithm>
#include <string>

namespace hail_hydra {
namespace gui {

void GuiApp::draw_home() {
  const float gap = ImGui::GetStyle().ItemSpacing.x;
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const float left_w = std::max(220.0f, avail.x * 0.55f - gap * 0.5f);

  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(2.0f, 2.0f));
  ImGui::BeginChild("home_left", ImVec2(left_w, avail.y), ImGuiChildFlags_None,
                    ImGuiWindowFlags_None);
  ImGui::PopStyleVar();
  {
    const bool free = core_->free();
    // ---- ควบคุมบอท
    group_begin("home_ctl_group", "ควบคุมบอท", ImVec2(0.0f, group_height(4, 14.0f)));
    if (colored_button("▶  เริ่มบอท", ImVec2(150.0f, 38.0f), core_->start_enabled(),
                       ui::kGreen, ui::kGreenActive, "#1f7a30", ui::kGreenOff, "#ffffff")) {
      core_->on_start(dialogs_);
    }
    ImGui::SameLine();
    if (colored_button("■  หยุด", ImVec2(120.0f, 38.0f), core_->stop_enabled(), ui::kRed,
                       ui::kRedActive, "#a51e1f", ui::kRedOff, "#ffffff")) {
      core_->on_stop();
    }
    ImGui::SameLine(0.0f, 18.0f);
    ImGui::BeginDisabled(!free);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("task:");
    ImGui::SameLine();
    if (ImGui::RadioButton("quest", core_->task() == "quest")) core_->set_task("quest");
    ImGui::SameLine();
    if (ImGui::RadioButton("farm", core_->task() == "farm")) core_->set_task("farm");
    ImGui::EndDisabled();

    ImGui::BeginDisabled(!core_->run_mode_enabled());
    if (ImGui::RadioButton("รันต่อเนื่องจนกว่าจะกดหยุด", core_->run_mode() == "continuous")) {
      core_->set_run_mode("continuous");
    }
    if (ImGui::RadioButton("รันเฉพาะ", core_->run_mode() == "cycles")) {
      core_->set_run_mode("cycles");
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!core_->cycles_enabled());
    ImGui::SetNextItemWidth(70.0f);
    std::string cycles = core_->cycles_text();
    if (ui::input_text_string("##cycles", &cycles)) core_->set_cycles_text(cycles);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextUnformatted("รอบ แล้วหยุด");

    ImGui::PushStyleColor(ImGuiCol_Text, ui::vec4(ui::kTextDim));
    ImGui::TextWrapped("%s",
                       "task: quest • บอทจะเริ่มจากบัญชีแรกที่ยังไม่เสร็จ (ดู state.json) "
                       "• เตรียม MuMu ให้พร้อมก่อนกดเริ่ม");
    ImGui::PopStyleColor();
    group_end();

    ImGui::Spacing();
    // ---- สถานะ
    group_begin("home_status_group", "สถานะ", ImVec2(0.0f, group_height(5, 0.0f) - 16.0f));
    struct Row {
      const char* label;
      std::string value;
    };
    const Row rows[] = {
        {"บัญชีปัจจุบัน:", core_->state_current()},
        {"ความคืบหน้า:", core_->state_progress()},
        {"ขั้นตอนล่าสุด:", core_->state_step()},
        {"เวลาที่รัน:", core_->elapsed_text()},
        {"รายละเอียด:", core_->phase()},
    };
    const float label_w = ImGui::CalcTextSize("บัญชีปัจจุบัน:").x + 14.0f;
    for (const auto& row : rows) {
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(row.label);
      ImGui::SameLine(label_w);
      ImGui::TextUnformatted(row.value.c_str());
    }
    group_end();

    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ui::vec4(ui::kTextDim));
    ImGui::TextWrapped("%s",
                       "หมายเหตุ: ข้อมูลความคืบหน้าอ่านจาก state.json • "
                       "ถ้าต้องการเริ่มนับใหม่จากบัญชีแรก ไปที่แท็บ 'เครื่องมือ' -> รีเซ็ตสถานะ");
    ImGui::PopStyleColor();
    ImGui::Spacing();

    // ---- สลับบัญชี (manual) — shared state with the Tools tab
    group_begin("home_switch_group", "สลับบัญชี (manual)", ImVec2(0.0f, group_height(1, 0.0f) - 4.0f));
    draw_switch_combo("##home_switch_combo", 260.0f);
    ImGui::SameLine();
    ImGui::BeginDisabled(!core_->tool_buttons_enabled());
    if (ImGui::Button("เริ่มสลับบัญชี")) core_->on_tool_switch_account(dialogs_);
    ImGui::EndDisabled();
    group_end();
  }
  ImGui::EndChild();

  ImGui::SameLine();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(2.0f, 2.0f));
  ImGui::BeginChild("home_right", ImVec2(0.0f, avail.y), ImGuiChildFlags_None,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar();
  draw_preview_group("home_preview_group", "ภาพหน้าจอล่าสุด", ImGui::GetContentRegionAvail());
  ImGui::EndChild();
}

}  // namespace gui
}  // namespace hail_hydra
