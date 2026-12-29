#include "gui/app.h"

#include "core/paths.h"
#include "core/time_util.h"
#include "core/utf8.h"
#include "harvest/ipc.h"
#include "harvest/items.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <system_error>

namespace hail_hydra {
namespace gui {

// ------------------------------------------------------------------ Win32 message boxes

namespace {

int message_box(HWND hwnd, const std::string& title, const std::string& message, UINT flags) {
  const std::wstring wtitle = utf8_to_wide(title);
  const std::wstring wmessage = utf8_to_wide(message);
  return static_cast<int>(MessageBoxW(hwnd, wmessage.c_str(), wtitle.c_str(), flags));
}

}  // namespace

void Win32Dialogs::error(const std::string& title, const std::string& message) {
  message_box(hwnd, title, message, MB_OK | MB_ICONERROR);
}

void Win32Dialogs::warning(const std::string& title, const std::string& message) {
  message_box(hwnd, title, message, MB_OK | MB_ICONWARNING);
}

void Win32Dialogs::info(const std::string& title, const std::string& message) {
  message_box(hwnd, title, message, MB_OK | MB_ICONINFORMATION);
}

bool Win32Dialogs::ask_yes_no(const std::string& title, const std::string& message) {
  return message_box(hwnd, title, message, MB_YESNO | MB_ICONQUESTION) == IDYES;
}

std::optional<bool> Win32Dialogs::ask_yes_no_cancel(const std::string& title,
                                                    const std::string& message) {
  const int res = message_box(hwnd, title, message, MB_YESNOCANCEL | MB_ICONQUESTION);
  if (res == IDYES) return true;
  if (res == IDNO) return false;
  return std::nullopt;
}

// ------------------------------------------------------------------ style

void apply_gui_style(float scale) {
  ImGuiStyle& s = ImGui::GetStyle();
  ImGui::StyleColorsDark();
  s.WindowRounding = 0.0f;
  s.ChildRounding = 0.0f;
  s.FrameRounding = 2.0f;
  s.PopupRounding = 4.0f;
  s.ScrollbarRounding = 0.0f;
  s.GrabRounding = 2.0f;
  s.TabRounding = 0.0f;
  s.FrameBorderSize = 1.0f;
  s.ChildBorderSize = 1.0f;
  s.WindowBorderSize = 1.0f;
  s.PopupBorderSize = 1.0f;
  s.WindowPadding = ImVec2(12.0f, 10.0f);
  s.FramePadding = ImVec2(8.0f, 4.0f);
  s.ItemSpacing = ImVec2(8.0f, 5.0f);
  s.ItemInnerSpacing = ImVec2(6.0f, 4.0f);
  s.ScrollbarSize = 12.0f;
  s.GrabMinSize = 10.0f;
  s.DisabledAlpha = 0.55f;

  s.Colors[ImGuiCol_Text] = ui::vec4(ui::kText);
  s.Colors[ImGuiCol_TextDisabled] = ui::vec4(ui::kTextDisabled);
  s.Colors[ImGuiCol_WindowBg] = ui::vec4(ui::kBg);
  s.Colors[ImGuiCol_ChildBg] = ui::vec4(ui::kBg);
  s.Colors[ImGuiCol_PopupBg] = ui::vec4(ui::kSurface);
  s.Colors[ImGuiCol_Border] = ui::vec4(ui::kBorder);
  s.Colors[ImGuiCol_BorderShadow] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
  s.Colors[ImGuiCol_FrameBg] = ui::vec4(ui::kSurfaceAlt);
  s.Colors[ImGuiCol_FrameBgHovered] = ui::vec4(ui::kBtnActive);
  s.Colors[ImGuiCol_FrameBgActive] = ui::vec4(ui::kBtnActive);
  s.Colors[ImGuiCol_TitleBg] = ui::vec4(ui::kBg);
  s.Colors[ImGuiCol_TitleBgActive] = ui::vec4(ui::kBg);
  s.Colors[ImGuiCol_TitleBgCollapsed] = ui::vec4(ui::kBg);
  s.Colors[ImGuiCol_MenuBarBg] = ui::vec4(ui::kSurface);
  s.Colors[ImGuiCol_ScrollbarBg] = ui::vec4(ui::kBg);
  s.Colors[ImGuiCol_ScrollbarGrab] = ui::vec4("#3a3d43");
  s.Colors[ImGuiCol_ScrollbarGrabHovered] = ui::vec4("#4a4e56");
  s.Colors[ImGuiCol_ScrollbarGrabActive] = ui::vec4("#5a5f68");
  s.Colors[ImGuiCol_CheckMark] = ui::vec4("#4c8bf5");
  s.Colors[ImGuiCol_SliderGrab] = ui::vec4(ui::kSelectBg);
  s.Colors[ImGuiCol_SliderGrabActive] = ui::vec4("#4c8bf5");
  s.Colors[ImGuiCol_Button] = ui::vec4(ui::kBtnBg);
  s.Colors[ImGuiCol_ButtonHovered] = ui::vec4(ui::kBtnActive);
  s.Colors[ImGuiCol_ButtonActive] = ui::vec4(ui::kBtnPressed);
  s.Colors[ImGuiCol_Header] = ui::vec4(ui::kTableHead);
  s.Colors[ImGuiCol_HeaderHovered] = ui::vec4(ui::kBtnActive);
  s.Colors[ImGuiCol_HeaderActive] = ui::vec4(ui::kSelectBg);
  s.Colors[ImGuiCol_Separator] = ui::vec4(ui::kBorder);
  s.Colors[ImGuiCol_SeparatorHovered] = ui::vec4(ui::kBorder);
  s.Colors[ImGuiCol_SeparatorActive] = ui::vec4(ui::kBorder);
  s.Colors[ImGuiCol_ResizeGrip] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
  s.Colors[ImGuiCol_TableHeaderBg] = ui::vec4(ui::kTableHead);
  s.Colors[ImGuiCol_TableBorderStrong] = ui::vec4(ui::kBorder);
  s.Colors[ImGuiCol_TableBorderLight] = ui::vec4("#2c2f34");
  s.Colors[ImGuiCol_TableRowBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
  s.Colors[ImGuiCol_TableRowBgAlt] = ImVec4(1.0f, 1.0f, 1.0f, 0.025f);
  s.Colors[ImGuiCol_TextSelectedBg] = ui::vec4(ui::kSelectBg, 0.6f);
  s.Colors[ImGuiCol_ModalWindowDimBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.55f);
  s.Colors[ImGuiCol_NavCursor] = ui::vec4(ui::kSelectBg);
  if (scale > 0.01f && std::fabs(scale - 1.0f) > 0.01f) s.ScaleAllSizes(scale);
}

// ------------------------------------------------------------------ lifecycle

GuiApp::GuiApp(HWND hwnd, D3D11Renderer& renderer, Win32Dialogs& dialogs,
               std::shared_ptr<GuiCore> core, std::string font_warning)
    : hwnd_(hwnd),
      renderer_(renderer),
      dialogs_(dialogs),
      core_(std::move(core)),
      font_warning_(std::move(font_warning)) {}

GuiApp::~GuiApp() = default;

bool GuiApp::init() {
  dialogs_.hwnd = hwnd_;
  const auto logo = asset_path("icon_hz.png");
  if (!logo.empty()) {
    logo_tex_.load_file(renderer_.device(), renderer_.context(), logo);
  }
  for (const auto& item : harvest_items()) {
    const auto path = harvest_icon_path(item.icon_rel);
    if (path.empty()) continue;
    auto tex = std::make_unique<Texture>();
    if (tex->load_file(renderer_.device(), renderer_.context(), path)) {
      harvest_icons_[item.id] = std::move(tex);
    }
  }
  start_time_ = now_sec();
  updater_ = std::make_unique<GuiUpdater>(app_root());
  next_update_check_ = start_time_ + 1.5;
  return true;
}

void GuiApp::frame() {
  dialogs_.hwnd = hwnd_;
  if (title_instance_ != core_->instance()) {
    title_instance_ = core_->instance();
    const std::wstring title =
        L"Hail Hydra - Instance " + std::to_wstring(static_cast<long long>(title_instance_));
    SetWindowTextW(hwnd_, title.c_str());
  }
  core_->poll_queue(dialogs_);
  core_->tick();
  core_->harvest().poll();
  if (updater_ != nullptr && now_sec() >= next_update_check_) {
    next_update_check_ = now_sec() + 6.0 * 3600.0;
    const UpdateSnapshot st = updater_->snapshot();
    if (st.can_update && (st.phase == UpdatePhase::Idle || st.phase == UpdatePhase::UpToDate)) {
      updater_->check(false);
    }
  }
  process_update_events();
  const int pending = core_->pending_tab();
  if (pending >= 0) {
    if (pending == 0) {
      core_->set_mode(GuiMode::Quest, dialogs_);
      active_mode_ = 0;
      quest_sub_ = 0;
      selected_account_ = -1;
    } else if (pending == 1) {
      core_->set_mode(GuiMode::Harvest, dialogs_);
      active_mode_ = 1;
      harvest_sub_ = 0;
      selected_account_ = -1;
    } else if (pending == 2) {
      set_current_sub(1);  // Accounts (in the active mode)
    } else if (pending == 3) {
      set_current_sub(2);  // Settings
    } else if (pending == 4) {
      set_current_sub(3);  // Tools
    }
    core_->clear_pending_tab();
  }
  if (!second_titlebar_done_ && now_sec() - start_time_ >= 0.4) {
    apply_dark_titlebar_window(hwnd_);
    second_titlebar_done_ = true;
  }
  process_close();
  if (quit_) return;
  draw_root();
}

void GuiApp::process_close() {
  if (!close_requested_ || quit_) return;
  if (update_apply_started_) {
    if (close_phase_ == 1 && core_->worker_alive() && now_sec() < close_deadline_) return;
    finalize_shutdown();
    return;
  }
  if (close_phase_ == 0) {
    if (core_->worker_alive()) {
      if (core_->status() == GuiStatus::Running) {
        if (!dialogs_.ask_yes_no("ปิดหน้าต่าง",
                                 "บอทกำลังทำงานอยู่ ต้องการหยุดบอทและปิดหรือไม่?")) {
          close_requested_ = false;
          return;
        }
        core_->on_stop();
      }
      close_deadline_ = now_sec() + 8.0;
      core_->set_phase_ui("กำลังหยุดก่อนปิดหน้าต่าง...");
      close_phase_ = 1;
      return;
    }
    if (!core_->confirm_close_accounts(dialogs_)) {
      close_requested_ = false;
      return;
    }
    finalize_shutdown();
    return;
  }
  // close_phase_ == 1: wait up to 8s for the bot worker to finish.
  if (core_->worker_alive() && now_sec() < close_deadline_) return;
  if (!core_->confirm_close_accounts(dialogs_)) {
    close_phase_ = 0;
    close_requested_ = false;
    return;
  }
  finalize_shutdown();
}

void GuiApp::finalize_shutdown() {
  if (!harvest_shutdown_done_) {
    core_->harvest().shutdown();
    harvest_shutdown_done_ = true;
  }
  quit_ = true;
}

void GuiApp::shutdown_final() {
  if (final_shutdown_done_) return;
  final_shutdown_done_ = true;
  if (!harvest_shutdown_done_) {
    core_->harvest().shutdown();
    harvest_shutdown_done_ = true;
  }
  if (updater_) updater_->shutdown();
  harvest_icons_.clear();
  logo_tex_.release();
  threads_detached_ = core_->detach_remaining_threads();
}

// ------------------------------------------------------------------ helpers

void GuiApp::group_begin(const char* id, const char* title, const ImVec2& size,
                         bool allow_scroll) {
  ImGui::PushStyleColor(ImGuiCol_ChildBg, ui::vec4(ui::kBg));
  ImGui::PushStyleColor(ImGuiCol_Border, ui::vec4(ui::kBorder));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
  const ImGuiWindowFlags flags =
      allow_scroll ? 0 : (ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::BeginChild(id, size, ImGuiChildFlags_Borders, flags);
  if (title != nullptr && *title != '\0') {
    ImGui::TextColored(ui::vec4(ui::kTextDim), "%s", title);
    ImGui::Spacing();
  }
}

void GuiApp::group_end() {
  ImGui::EndChild();
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor(2);
}

float GuiApp::group_height(int rows, float extra) const {
  const ImGuiStyle& st = ImGui::GetStyle();
  const float title = ImGui::GetTextLineHeight() + st.ItemSpacing.y;
  const float row = ImGui::GetFrameHeight() + st.ItemSpacing.y;
  return st.WindowPadding.y * 2.0f + title + static_cast<float>(rows) * row + extra + 4.0f;
}

bool GuiApp::colored_button(const char* label, const ImVec2& size, bool enabled,
                            const char* bg_hex, const char* hover_hex, const char* active_hex,
                            const char* off_bg_hex, const char* fg_hex) {
  ImGui::PushStyleColor(ImGuiCol_Button, ui::vec4(enabled ? bg_hex : off_bg_hex));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ui::vec4(enabled ? hover_hex : off_bg_hex));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, ui::vec4(enabled ? active_hex : off_bg_hex));
  ImGui::PushStyleColor(ImGuiCol_Text, ui::vec4(enabled ? fg_hex : ui::kTextDisabled));
  ImGui::PushStyleColor(ImGuiCol_TextDisabled, ui::vec4(ui::kTextDisabled));
  if (!enabled) ImGui::BeginDisabled();
  const bool clicked = ImGui::Button(label, size);
  if (!enabled) ImGui::EndDisabled();
  ImGui::PopStyleColor(5);
  return clicked && enabled;
}

void GuiApp::draw_switch_combo(const char* id, float width) {
  const auto labels = switch_combo_labels(core_->accounts());
  const bool enabled = core_->switch_combo_enabled();
  if (!enabled) ImGui::BeginDisabled();
  ImGui::SetNextItemWidth(width <= 0.0f ? -1.0f : width);
  const std::string current = core_->switch_combo_text();
  const char* preview = current.empty() ? "" : current.c_str();
  if (ImGui::BeginCombo(id, preview)) {
    for (size_t i = 0; i < labels.size(); ++i) {
      const bool selected = static_cast<int>(i) == core_->switch_index();
      if (ImGui::Selectable(labels[i].c_str(), selected)) {
        core_->set_switch_index(static_cast<int>(i));
      }
      if (selected) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  if (!enabled) ImGui::EndDisabled();
}

// ------------------------------------------------------------------ main layout

void GuiApp::draw_header() {
  const ImGuiStyle& st = ImGui::GetStyle();
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float right_x = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - st.WindowPadding.x;
  const float top_y = origin.y;
  ImGui::BeginGroup();
  if (logo_tex_.valid()) {
    ImGui::Image(logo_tex_.id(), ImVec2(40.0f, 40.0f));
    ImGui::SameLine();
  }
  ImGui::BeginGroup();
  ImGui::TextUnformatted("Hail Hydra");
  ImGui::TextColored(ui::vec4(ui::kTextDim), "%s",
                     "บอท Ragnarok: The New World บน MuMu Player • task: quest");
  ImGui::EndGroup();
  ImGui::EndGroup();
  const ImVec2 cursor_after_header = ImGui::GetCursorScreenPos();

  const BadgeStyle badge = bot_status_badge(core_->status() == GuiStatus::Running,
                                            core_->status() == GuiStatus::Stopping);
  const ImVec2 tsize = ImGui::CalcTextSize(badge.label.c_str());
  const float bw = tsize.x + 32.0f;
  const float bh = tsize.y + 14.0f;
  const ImVec2 bmin(right_x - bw, top_y + 4.0f);
  const ImVec2 bmax(right_x, bmin.y + bh);

  if (updater_ != nullptr) {
    const UpdateSnapshot us = updater_->snapshot();
    std::string btn_label = "ตรวจสอบอัปเดต";
    std::string btn_tip = "ตรวจสอบเวอร์ชันใหม่จาก GitHub Releases";
    bool btn_enabled = us.can_update && !update_apply_started_;
    bool btn_highlight = false;
    if (!us.can_update) {
      btn_label = us.update_in_progress ? "กำลังอัปเดต..." : "อัปเดต";
      btn_tip = us.message;
    } else if (update_apply_started_) {
      btn_label = "กำลังอัปเดต...";
      btn_enabled = false;
      btn_tip = "กำลังปิดโปรแกรมเพื่อติดตั้งอัปเดต";
    } else {
      switch (us.phase) {
        case UpdatePhase::Checking:
          btn_label = "กำลังตรวจสอบ...";
          btn_enabled = false;
          break;
        case UpdatePhase::Downloading: {
          const int pct = static_cast<int>(us.progress * 100.0 + 0.5);
          btn_label = "กำลังอัปเดต " + std::to_string(pct) + "%";
          btn_enabled = false;
          btn_tip = us.message;
          break;
        }
        case UpdatePhase::Available:
          btn_label = "อัปเดต v" + us.latest_version;
          btn_highlight = true;
          btn_tip = "ดาวน์โหลดและติดตั้งเวอร์ชัน " + us.latest_version;
          break;
        case UpdatePhase::Failed:
          if (us.has_manifest) {
            btn_label = "ลองอัปเดตอีกครั้ง";
            btn_highlight = true;
          }
          btn_tip = us.message;
          break;
        case UpdatePhase::Ready:
          btn_label = "ติดตั้งอัปเดต";
          btn_highlight = true;
          btn_tip = "ปิดโปรแกรม อัปเดต และเปิดใหม่";
          break;
        case UpdatePhase::Idle:
        case UpdatePhase::UpToDate:
        default:
          break;
      }
    }

    const float gap = 8.0f;
    const float btn_w = ui::button_width(btn_label.c_str());
    const float btn_x = bmin.x - gap - btn_w;
    const std::string ver = "v" + us.current_version;
    const float ver_w = ImGui::CalcTextSize(ver.c_str()).x;
    const float ver_x = btn_x - 10.0f - ver_w;
    ImGui::SetCursorScreenPos(ImVec2(ver_x, top_y + 8.0f));
    ImGui::TextColored(ui::vec4(ui::kTextDim), "%s", ver.c_str());
    ImGui::SetCursorScreenPos(ImVec2(btn_x, top_y + 1.0f));
    const char* bg = btn_highlight ? "#b35c12" : ui::kBtnBg;
    const char* hover = btn_highlight ? "#d9772a" : ui::kBtnActive;
    const char* active = btn_highlight ? "#a3520f" : ui::kBtnPressed;
    if (colored_button(btn_label.c_str(), ImVec2(0.0f, 0.0f), btn_enabled, bg, hover, active,
                       ui::kBtnBg, "#ffffff") &&
        btn_enabled) {
      handle_update_click();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && !btn_tip.empty()) {
      ImGui::SetTooltip("%s", btn_tip.c_str());
    }
  }

  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(bmin, bmax, ui::rgba(badge.bg_hex.c_str()), 2.0f);
  dl->AddText(ImVec2(bmin.x + 16.0f, bmin.y + 7.0f), ui::rgba(badge.fg_hex.c_str()),
              badge.label.c_str());
  // The right-side controls above moved the cursor with SetCursorScreenPos;
  // restore it so the tab bars on the left continue below the header.
  ImGui::SetCursorScreenPos(cursor_after_header);
}

int GuiApp::current_sub() const { return active_mode_ == 0 ? quest_sub_ : harvest_sub_; }

void GuiApp::set_current_sub(int sub) {
  if (active_mode_ == 0) {
    quest_sub_ = sub;
  } else {
    harvest_sub_ = sub;
  }
}

void GuiApp::switch_mode(int mode) {
  if (mode == active_mode_) return;
  if (core_->accounts_dirty()) {
    if (!dialogs_.ask_yes_no(
            "บัญชียังไม่บันทึก",
            "มีการแก้ไขรายชื่อบัญชีที่ยังไม่บันทึก — ต้องการสลับโหมดหรือไม่?\n"
            "การแก้ไขที่ยังไม่บันทึกจะถูกทิ้ง และ Quest/Harvest แยกไฟล์บัญชีกับสถานะจากกัน")) {
      return;
    }
  }
  core_->set_mode(mode == 1 ? GuiMode::Harvest : GuiMode::Quest, dialogs_);
  active_mode_ = mode;
  selected_account_ = -1;
}

void GuiApp::switch_sub_tab(int sub) {
  if (current_sub() == 1 && sub != 1 && core_->accounts_dirty()) {
    if (!dialogs_.ask_yes_no(
            "บัญชียังไม่บันทึก",
            "มีการแก้ไขรายชื่อบัญชีที่ยังไม่บันทึก — ต้องการออกจากแท็บ 'บัญชี' หรือไม่?")) {
      return;
    }
  }
  set_current_sub(sub);
}

void GuiApp::draw_tab_bar() {
  static const char* kModes[] = {"Quest", "Harvest"};
  ImGui::PushID("mode_tabs");
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(22.0f, 8.0f));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.0f, 0.0f));
  for (int i = 0; i < 2; ++i) {
    if (i > 0) ImGui::SameLine();
    const bool active = active_mode_ == i;
    ImGui::PushStyleColor(ImGuiCol_Button, ui::vec4(active ? ui::kTabSelected : ui::kSurface));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                          ui::vec4(active ? ui::kTabSelected : ui::kTabHovered));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ui::vec4(ui::kTabSelected));
    ImGui::PushStyleColor(ImGuiCol_Text, ui::vec4(active ? ui::kText : ui::kTextDim));
    if (ImGui::Button(kModes[i]) && i != active_mode_) switch_mode(i);
    ImGui::PopStyleColor(4);
  }
  ImGui::PopStyleVar(2);
  ImGui::PopID();
}

void GuiApp::draw_sub_tab_bar() {
  const char* labels[4] = {active_mode_ == 0 ? "Quest" : "Harvest", "บัญชี", "ตั้งค่า", "เครื่องมือ"};
  const int sub = current_sub();
  ImGui::PushID("sub_tabs");
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(14.0f, 5.0f));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.0f, 0.0f));
  for (int i = 0; i < 4; ++i) {
    if (i > 0) ImGui::SameLine();
    const bool active = sub == i;
    ImGui::PushStyleColor(ImGuiCol_Button, ui::vec4(active ? ui::kTabSelected : ui::kSurface));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                          ui::vec4(active ? ui::kTabSelected : ui::kTabHovered));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ui::vec4(ui::kTabSelected));
    ImGui::PushStyleColor(ImGuiCol_Text, ui::vec4(active ? ui::kText : ui::kTextDim));
    if (ImGui::Button(labels[i]) && i != sub) switch_sub_tab(i);
    ImGui::PopStyleColor(4);
  }
  ImGui::PopStyleVar(2);
  ImGui::PopID();
}

void GuiApp::draw_log_strip(float height) {
  ImGui::PushStyleColor(ImGuiCol_ChildBg, ui::vec4(ui::kBg));
  ImGui::PushStyleColor(ImGuiCol_Border, ui::vec4(ui::kBorder));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
  ImGui::BeginChild("main_log_group", ImVec2(0.0f, height), ImGuiChildFlags_Borders,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::TextColored(ui::vec4(ui::kTextDim), "%s", "Log ล่าสุด");
  ImGui::SameLine();
  const float bw = ui::button_width("ล้าง log");
  ImGui::SetCursorPosX(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - bw);
  if (ImGui::Button("ล้าง log")) core_->clear_log();
  ImVec2 avail = ImGui::GetContentRegionAvail();
  main_log_view_.draw("##main_log", core_->log_lines(),
                      ImVec2(avail.x, std::max(20.0f, avail.y)));
  ImGui::EndChild();
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor(2);
}

void GuiApp::draw_root() {
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(vp->WorkPos);
  ImGui::SetNextWindowSize(vp->WorkSize);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 10.0f));
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ui::vec4(ui::kBg));
  ImGui::Begin("##root", nullptr,
               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus |
                   ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  draw_header();
  if (!font_warning_.empty()) {
    ImGui::PushStyleColor(ImGuiCol_Text, ui::vec4("#e5c07b"));
    ImGui::TextWrapped("%s", font_warning_.c_str());
    ImGui::PopStyleColor();
  }
  ImGui::Spacing();
  draw_tab_bar();
  ImGui::Spacing();
  draw_sub_tab_bar();
  ImGui::Spacing();
  const float avail_h = ImGui::GetContentRegionAvail().y;
  const float spacing = ImGui::GetStyle().ItemSpacing.y;
  const int sub = current_sub();
  // แท็บ Harvest มี log ของตัวเองอยู่แล้ว (และไม่ควรแสดง log Quest ปนมา)
  const bool show_quest_log = active_mode_ == 0;
  const float log_h =
      show_quest_log ? std::clamp(avail_h * 0.22f, 130.0f, 170.0f) : 0.0f;
  const float content_h = show_quest_log
                              ? std::max(120.0f, avail_h - log_h - spacing * 2.0f)
                              : std::max(120.0f, avail_h);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(2.0f, 2.0f));
  ImGui::BeginChild("tab_content", ImVec2(0.0f, content_h), ImGuiChildFlags_None,
                    ImGuiWindowFlags_None);
  ImGui::PopStyleVar();
  if (sub == 0) {
    if (active_mode_ == 0) {
      draw_home();
    } else {
      draw_harvest();
    }
  } else if (sub == 1) {
    draw_accounts();
  } else if (sub == 2) {
    draw_settings();
  } else if (sub == 3) {
    draw_tools();
  }
  ImGui::EndChild();
  if (show_quest_log) {
    ImGui::Spacing();
    draw_log_strip(log_h);
  }
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
}

// ------------------------------------------------------------------ updater

void GuiApp::process_update_events() {
  if (!updater_) return;
  const UpdateSnapshot st = updater_->snapshot();
  if (st.revision == seen_update_revision_) return;
  seen_update_revision_ = st.revision;
  if (st.phase == UpdatePhase::Available) {
    update_show_error_ = false;
    update_show_up_to_date_ = false;
    if (update_prompt_available_) {
      update_prompt_available_ = false;
      prompt_update_available(st);
    }
    return;
  }
  if (st.phase == UpdatePhase::Failed) {
    const bool show = update_show_error_;
    update_show_error_ = false;
    update_show_up_to_date_ = false;
    update_prompt_available_ = false;
    update_apply_after_download_ = false;
    if (show) dialogs_.error("อัปเดตโปรแกรม", st.message);
    return;
  }
  if (st.phase == UpdatePhase::UpToDate) {
    const bool show = update_show_up_to_date_;
    update_show_error_ = false;
    update_show_up_to_date_ = false;
    update_prompt_available_ = false;
    if (show) dialogs_.info("อัปเดตโปรแกรม", st.message);
    return;
  }
  if (st.phase == UpdatePhase::Ready && update_apply_after_download_) {
    update_show_error_ = false;
    update_show_up_to_date_ = false;
    update_prompt_available_ = false;
    update_apply_after_download_ = false;
    begin_update_apply();
  }
}

void GuiApp::check_update_manual() {
  if (!updater_ || update_apply_started_) return;
  const UpdateSnapshot st = updater_->snapshot();
  if (!st.can_update) return;
  if (st.phase != UpdatePhase::Idle && st.phase != UpdatePhase::UpToDate &&
      st.phase != UpdatePhase::Failed) {
    return;
  }
  update_show_up_to_date_ = true;
  update_show_error_ = true;
  update_prompt_available_ = true;
  updater_->check(true);
}

void GuiApp::prompt_update_available(const UpdateSnapshot& st) {
  if (!updater_) return;
  std::string notes = st.notes;
  constexpr std::size_t kMaxNotes = 4000;
  if (notes.size() > kMaxNotes) {
    notes.resize(kMaxNotes);
    notes += "\n...";
  }
  std::string message;
  message += "มีเวอร์ชันใหม่พร้อมอัปเดต\n\n";
  message += "เวอร์ชันปัจจุบัน: v" + st.current_version + "\n";
  message += "เวอร์ชันใหม่: v" + st.latest_version + "\n\n";
  if (!notes.empty()) {
    message += "รายละเอียด:\n" + notes + "\n\n";
  }
  message +=
      "เมื่อยืนยัน โปรแกรมจะดาวน์โหลดและตรวจสอบไฟล์ จากนั้นจะหยุดบอท/harvest "
      "ปิดโปรแกรม อัปเดตไฟล์โปรแกรม และเปิดใหม่ให้อัตโนมัติ\n\n"
      "ข้อมูลบัญชี config state log และรูปภาพจะไม่ถูกลบ\n\n"
      "ดำเนินการต่อหรือไม่?";
  if (!dialogs_.ask_yes_no("อัปเดตโปรแกรม", message)) return;
  update_apply_after_download_ = true;
  update_show_error_ = true;
  update_show_up_to_date_ = false;
  update_prompt_available_ = false;
  if (!updater_->start_download()) {
    update_apply_after_download_ = false;
    update_show_error_ = false;
    dialogs_.error("อัปเดตโปรแกรม", "ไม่สามารถเริ่มดาวน์โหลดอัปเดตได้");
  }
}

void GuiApp::handle_update_click() {
  if (!updater_ || update_apply_started_) return;
  const UpdateSnapshot st = updater_->snapshot();
  if (!st.can_update) return;
  switch (st.phase) {
    case UpdatePhase::Available:
      prompt_update_available(st);
      break;
    case UpdatePhase::Ready:
      begin_update_apply();
      break;
    case UpdatePhase::Failed:
      if (st.has_manifest) {
        update_apply_after_download_ = true;
        update_show_error_ = true;
        update_show_up_to_date_ = false;
        update_prompt_available_ = false;
        if (!updater_->start_download()) {
          update_apply_after_download_ = false;
          update_show_error_ = false;
          dialogs_.error("อัปเดตโปรแกรม", "ไม่สามารถเริ่มดาวน์โหลดอัปเดตได้");
        }
      } else {
        check_update_manual();
      }
      break;
    case UpdatePhase::Idle:
    case UpdatePhase::UpToDate:
      check_update_manual();
      break;
    case UpdatePhase::Checking:
    case UpdatePhase::Downloading:
    default:
      break;
  }
}

void GuiApp::begin_update_apply() {
  if (update_apply_started_ || !updater_) return;
  const UpdateSnapshot st = updater_->snapshot();
  if (st.phase != UpdatePhase::Ready || !st.can_update) return;
  if (!core_->confirm_close_accounts(dialogs_)) return;

  bool stop_bot = false;
  if (core_->worker_alive() && core_->status() == GuiStatus::Running) {
    if (!dialogs_.ask_yes_no(
            "อัปเดตโปรแกรม",
            "บอทกำลังทำงานอยู่ ต้องหยุดบอทก่อนปิดโปรแกรมเพื่อติดตั้งอัปเดต\n"
            "ต้องการหยุดบอทและอัปเดตตอนนี้หรือไม่?")) {
      return;
    }
    stop_bot = true;
  }

  DWORD worker_pid = 0;
  const auto harvest_pid = read_pid(core_->harvest().paths().pid_file());
  if (harvest_pid && pid_alive(harvest_pid)) {
    worker_pid = static_cast<DWORD>(*harvest_pid);
  }
  std::string error;
  if (!updater_->launch_helper(GetCurrentProcessId(), worker_pid, error)) {
    dialogs_.error("อัปเดตไม่สำเร็จ", error);
    return;
  }

  if (stop_bot) core_->on_stop();
  update_apply_started_ = true;
  close_requested_ = true;
  if (core_->worker_alive()) {
    close_phase_ = 1;
    close_deadline_ = now_sec() + 8.0;
    core_->set_phase_ui("กำลังหยุดก่อนอัปเดต...");
  } else {
    close_phase_ = 0;
    finalize_shutdown();
  }
}

}  // namespace gui
}  // namespace hail_hydra
