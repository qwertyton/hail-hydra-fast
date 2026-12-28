#include "gui/app.h"

#include "gui/ui_common.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace hail_hydra {
namespace gui {

namespace {

void copy_to_buf(char* buf, size_t size, const std::string& text) {
  const size_t n = std::min(text.size(), size - 1);
  if (n > 0) std::memcpy(buf, text.data(), n);
  buf[n] = '\0';
}

}  // namespace

void GuiApp::open_account_modal(bool editing, int index) {
  if (core_->status() != GuiStatus::Idle || core_->tool_busy()) {
    dialogs_.info("บอทกำลังทำงาน", "หยุดบอทก่อนแก้ไขรายชื่อบัญชี");
    return;
  }
  account_editing_ = editing;
  account_edit_index_ = index;
  account_form_error_.clear();
  if (editing && index >= 0 && index < static_cast<int>(core_->accounts().size())) {
    const Account& acc = core_->accounts()[static_cast<size_t>(index)];
    copy_to_buf(account_id_buf_, sizeof(account_id_buf_), acc.id);
    copy_to_buf(account_pw_buf_, sizeof(account_pw_buf_), acc.password);
    copy_to_buf(account_note_buf_, sizeof(account_note_buf_), acc.note);
  } else {
    account_id_buf_[0] = '\0';
    account_pw_buf_[0] = '\0';
    account_note_buf_[0] = '\0';
  }
  account_form_focus_ = true;
  open_account_popup_ = true;
}

void GuiApp::submit_account_modal() {
  std::optional<Account> existing;
  if (account_editing_ && account_edit_index_ >= 0 &&
      account_edit_index_ < static_cast<int>(core_->accounts().size())) {
    existing = core_->accounts()[static_cast<size_t>(account_edit_index_)];
  }
  const auto result = validate_account_edit(existing, account_id_buf_, account_pw_buf_,
                                            account_note_buf_);
  if (!result.ok) {
    account_form_error_ = result.error;
    return;
  }
  if (account_editing_) {
    core_->edit_account(account_edit_index_, result.account);
    selected_account_ = account_edit_index_;
  } else {
    core_->add_account(result.account);
    selected_account_ = static_cast<int>(core_->accounts().size()) - 1;
  }
  account_form_error_.clear();
  ImGui::CloseCurrentPopup();
}

void GuiApp::draw_accounts() {
  ImGui::PushStyleColor(ImGuiCol_Text, ui::vec4(ui::kTextDim));
  ImGui::TextWrapped("%s", core_->accounts_header_text().c_str());
  ImGui::TextWrapped("%s",
                     "ลำดับในตาราง = ลำดับการ login (บอทเริ่มจากบัญชีแรกที่ยังไม่เสร็จ) • "
                     "รหัสผ่านเก็บเป็น plain text ในไฟล์เหมือนเดิม • แก้ไข/ลบได้เมื่อบอทหยุด");
  ImGui::PopStyleColor();
  ImGui::Spacing();

  const bool free = core_->acc_buttons_enabled();
  const ImGuiStyle& st = ImGui::GetStyle();

  ImGui::BeginDisabled(!free);
  if (ImGui::Button("+ เพิ่ม")) open_account_modal(false, -1);
  ImGui::SameLine();
  if (ImGui::Button("แก้ไข")) {
    if (selected_account_ < 0 ||
        selected_account_ >= static_cast<int>(core_->accounts().size())) {
      dialogs_.info("เลือกบัญชี", "กรุณาเลือกบัญชีในตารางก่อน");
    } else {
      open_account_modal(true, selected_account_);
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("ลบ")) {
    if (selected_account_ < 0 ||
        selected_account_ >= static_cast<int>(core_->accounts().size())) {
      dialogs_.info("เลือกบัญชี", "กรุณาเลือกบัญชีในตารางก่อน");
    } else {
      const Account& acc = core_->accounts()[static_cast<size_t>(selected_account_)];
      delete_index_ = selected_account_;
      delete_prompt_ = "ลบบัญชี #" + std::to_string(selected_account_ + 1) + ": " + acc.id + " ?";
      open_delete_popup_ = true;
    }
  }
  ImGui::SameLine();
  auto move_selected = [&](int delta) {
    if (selected_account_ < 0 ||
        selected_account_ >= static_cast<int>(core_->accounts().size())) {
      dialogs_.info("เลือกบัญชี", "กรุณาเลือกบัญชีในตารางก่อน");
      return;
    }
    const int new_index = selected_account_ + delta;
    if (new_index < 0 || new_index >= static_cast<int>(core_->accounts().size())) return;
    core_->move_account(selected_account_, delta);
    selected_account_ = new_index;
  };
  if (ImGui::Button("↑ ขึ้น")) move_selected(-1);
  ImGui::SameLine();
  if (ImGui::Button("↓ ลง")) move_selected(1);
  ImGui::EndDisabled();

  const std::string dirty = core_->accounts_dirty_text();
  const float dirty_w =
      dirty.empty() ? 0.0f : ImGui::CalcTextSize(dirty.c_str()).x + st.ItemSpacing.x;
  const float btns_w = ui::button_width("บันทึก") + ui::button_width("โหลดใหม่") +
                       ui::button_width("เปิดใน Notepad") + st.ItemSpacing.x * 2.0f;
  ImGui::SameLine();
  const float target_x = ImGui::GetWindowWidth() - st.WindowPadding.x - dirty_w - btns_w;
  if (target_x > ImGui::GetCursorPosX()) ImGui::SetCursorPosX(target_x);
  if (!dirty.empty()) {
    ImGui::PushStyleColor(ImGuiCol_Text, ui::vec4("#e5c07b"));
    ImGui::TextUnformatted(dirty.c_str());
    ImGui::PopStyleColor();
    ImGui::SameLine();
  }
  ImGui::BeginDisabled(!free);
  if (ImGui::Button("บันทึก")) core_->on_account_save(dialogs_);
  ImGui::SameLine();
  if (ImGui::Button("โหลดใหม่")) {
    core_->on_account_reload(dialogs_);
    if (selected_account_ >= static_cast<int>(core_->accounts().size())) {
      selected_account_ = static_cast<int>(core_->accounts().size()) - 1;
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("เปิดใน Notepad")) core_->on_account_notepad(dialogs_);
  ImGui::EndDisabled();

  ImGui::Spacing();
  const float table_h = std::max(120.0f, ImGui::GetContentRegionAvail().y);
  if (ImGui::BeginTable("accounts_table", 5,
                        ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_BordersOuter |
                            ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
                            ImGuiTableFlags_Resizable,
                        ImVec2(0.0f, table_h))) {
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 48.0f);
    ImGui::TableSetupColumn("ID / อีเมล", ImGuiTableColumnFlags_WidthStretch, 2.2f);
    ImGui::TableSetupColumn("รหัสผ่าน", ImGuiTableColumnFlags_WidthStretch, 1.3f);
    ImGui::TableSetupColumn("บันทึกย่อ", ImGuiTableColumnFlags_WidthStretch, 1.7f);
    ImGui::TableSetupColumn("สถานะ", ImGuiTableColumnFlags_WidthFixed, 110.0f);
    ImGui::TableHeadersRow();

    const auto& accounts = core_->accounts();
    if (selected_account_ >= static_cast<int>(accounts.size())) {
      selected_account_ = static_cast<int>(accounts.size()) - 1;
    }
    for (int i = 0; i < static_cast<int>(accounts.size()); ++i) {
      const Account& acc = accounts[static_cast<size_t>(i)];
      const bool done = core_->done_ids().count(acc.id) != 0;
      ImGui::TableNextRow();
      ImGui::PushID(i);
      ImGui::TableSetColumnIndex(0);
      const std::string row_label = "#" + std::to_string(i + 1);
      if (ImGui::Selectable(row_label.c_str(), selected_account_ == i,
                            ImGuiSelectableFlags_SpanAllColumns |
                                ImGuiSelectableFlags_AllowDoubleClick)) {
        selected_account_ = i;
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && free) {
          open_account_modal(true, i);
        }
      }
      ImGui::TableSetColumnIndex(1);
      ImGui::TextUnformatted(acc.id.c_str());
      ImGui::TableSetColumnIndex(2);
      ImGui::TextUnformatted(mask_secret(acc.password).c_str());
      ImGui::TableSetColumnIndex(3);
      ImGui::TextUnformatted(acc.note.c_str());
      ImGui::TableSetColumnIndex(4);
      ImGui::PushStyleColor(ImGuiCol_Text,
                            ui::vec4(done ? "#7ee787" : ui::kTextDim));
      ImGui::TextUnformatted(account_status_text(done).c_str());
      ImGui::PopStyleColor();
      ImGui::PopID();
    }
    ImGui::EndTable();
  }

  draw_account_modals();
}

void GuiApp::draw_account_modals() {
  if (open_account_popup_) {
    ImGui::OpenPopup("##account_modal");
    open_account_popup_ = false;
  }
  const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
  ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.4f));
  if (ImGui::BeginPopupModal("##account_modal", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::TextUnformatted(account_editing_ ? "แก้ไขบัญชี" : "เพิ่มบัญชี");
    ImGui::Separator();
    ImGui::Spacing();
    const float label_w = ImGui::CalcTextSize("ID / อีเมล:").x + 16.0f;
    bool submit = false;

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("ID / อีเมล:");
    ImGui::SameLine(label_w);
    ImGui::SetNextItemWidth(360.0f);
    if (account_form_focus_) {
      ImGui::SetKeyboardFocusHere();
      account_form_focus_ = false;
    }
    const bool enter_id =
        ImGui::InputText("##acc_id", account_id_buf_, sizeof(account_id_buf_),
                         ImGuiInputTextFlags_EnterReturnsTrue);
    submit = submit || enter_id;

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("รหัสผ่าน:");
    ImGui::SameLine(label_w);
    ImGui::SetNextItemWidth(360.0f);
    const bool enter_pw =
        ImGui::InputText("##acc_pw", account_pw_buf_, sizeof(account_pw_buf_),
                         ImGuiInputTextFlags_Password | ImGuiInputTextFlags_EnterReturnsTrue);
    submit = submit || enter_pw;

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("บันทึกย่อ:");
    ImGui::SameLine(label_w);
    ImGui::SetNextItemWidth(360.0f);
    const bool enter_note =
        ImGui::InputText("##acc_note", account_note_buf_, sizeof(account_note_buf_),
                         ImGuiInputTextFlags_EnterReturnsTrue);
    submit = submit || enter_note;

    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ui::vec4(ui::kTextDim));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 430.0f);
    ImGui::TextUnformatted(
        "ห้ามมีเครื่องหมาย , ใน ID/รหัสผ่าน • รหัสผ่านจะถูกเก็บเป็น plain text ในไฟล์บัญชี");
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    if (!account_form_error_.empty()) {
      ImGui::PushStyleColor(ImGuiCol_Text, ui::vec4("#f47067"));
      ImGui::TextUnformatted(account_form_error_.c_str());
      ImGui::PopStyleColor();
    }
    ImGui::Spacing();
    const float bw = 100.0f + 90.0f + ImGui::GetStyle().ItemSpacing.x;
    ImGui::SetCursorPosX(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - bw);
    if (colored_button("บันทึก", ImVec2(100.0f, 0.0f), true, ui::kGreen, ui::kGreenActive,
                       "#1f7a30", ui::kGreenOff, "#ffffff")) {
      submit = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("ยกเลิก", ImVec2(90.0f, 0.0f))) ImGui::CloseCurrentPopup();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    if (submit) submit_account_modal();
    ImGui::EndPopup();
  }

  if (open_delete_popup_) {
    ImGui::OpenPopup("##delete_modal");
    open_delete_popup_ = false;
  }
  ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.4f));
  if (ImGui::BeginPopupModal("##delete_modal", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::TextUnformatted("ยืนยันการลบ");
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::TextUnformatted(delete_prompt_.c_str());
    ImGui::Spacing();
    if (colored_button("ลบ", ImVec2(90.0f, 0.0f), true, ui::kRed, ui::kRedActive, "#a51e1f",
                       ui::kRedOff, "#ffffff")) {
      const int had = static_cast<int>(core_->accounts().size());
      if (delete_index_ >= 0 && delete_index_ < had) {
        core_->delete_account(delete_index_);
      }
      const int now = static_cast<int>(core_->accounts().size());
      selected_account_ = std::min(delete_index_, now - 1);
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("ยกเลิก", ImVec2(90.0f, 0.0f))) ImGui::CloseCurrentPopup();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
}

}  // namespace gui
}  // namespace hail_hydra
