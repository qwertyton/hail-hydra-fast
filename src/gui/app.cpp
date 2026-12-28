#include "gui/app.h"

#include "core/time_util.h"
#include "core/utf8.h"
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
  return true;
}

void GuiApp::update_preview_texture() {
  cv::Mat mat;
  if (!core_->take_preview(&mat)) return;
  if (mat.empty()) return;
  if (preview_tex_.update_mat(renderer_.device(), renderer_.context(), mat)) {
    preview_failed_ = false;
  } else {
    preview_failed_ = true;
  }
}

void GuiApp::frame() {
  dialogs_.hwnd = hwnd_;
  core_->poll_queue(dialogs_);
  core_->tick();
  core_->harvest().poll();
  const int pending = core_->pending_tab();
  if (pending >= 0) {
    active_tab_ = pending;
    core_->clear_pending_tab();
  }
  if (!second_titlebar_done_ && now_sec() - start_time_ >= 0.4) {
    apply_dark_titlebar_window(hwnd_);
    second_titlebar_done_ = true;
  }
  process_close();
  if (quit_) return;
  update_preview_texture();
  draw_root();
}

void GuiApp::process_close() {
  if (!close_requested_ || quit_) return;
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
  harvest_icons_.clear();
  preview_tex_.release();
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

void GuiApp::draw_preview_group(const char* id, const char* title, const ImVec2& size) {
  group_begin(id, title, size);
  const bool has_path = !core_->preview_path().empty();
  const float footer_h =
      has_path ? (ImGui::GetTextLineHeight() * 2.0f + ImGui::GetStyle().ItemSpacing.y) : 0.0f;
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const ImVec2 area(std::max(10.0f, avail.x), std::max(10.0f, avail.y - footer_h));
  ImGui::PushStyleColor(ImGuiCol_ChildBg, ui::vec4(ui::kPreviewBg));
  ImGui::PushStyleColor(ImGuiCol_Border, ui::vec4(ui::kBorder));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4.0f, 4.0f));
  ImGui::BeginChild("##preview_area", area, ImGuiChildFlags_Borders,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  if (preview_failed_) {
    ImGui::TextColored(ui::vec4("#f47067"), "แสดงตัวอย่างไม่ได้");
  } else if (preview_tex_.valid()) {
    const ImVec2 inner = ImGui::GetContentRegionAvail();
    const float scale = std::min(inner.x / static_cast<float>(preview_tex_.width()),
                                 inner.y / static_cast<float>(preview_tex_.height()));
    const ImVec2 disp(static_cast<float>(preview_tex_.width()) * scale,
                      static_cast<float>(preview_tex_.height()) * scale);
    const ImVec2 cur = ImGui::GetCursorPos();
    ImGui::SetCursorPos(ImVec2(cur.x + std::max(0.0f, (inner.x - disp.x) * 0.5f),
                               cur.y + std::max(0.0f, (inner.y - disp.y) * 0.5f)));
    ImGui::Image(preview_tex_.id(), disp);
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
  } else {
    const ImVec2 base = ImGui::GetCursorScreenPos();
    const ImVec2 inner = ImGui::GetContentRegionAvail();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const char* msg1 = "ยังไม่มีภาพหน้าจอ";
    const char* msg2 = "(กด 'แคปหน้าจอ' ในแท็บเครื่องมือ)";
    const ImVec2 s1 = ImGui::CalcTextSize(msg1);
    const ImVec2 s2 = ImGui::CalcTextSize(msg2);
    const float cx = base.x + inner.x * 0.5f;
    const float cy = base.y + inner.y * 0.5f;
    dl->AddText(ImVec2(cx - s1.x * 0.5f, cy - s1.y - 2.0f), ui::rgba(ui::kTextDim), msg1);
    dl->AddText(ImVec2(cx - s2.x * 0.5f, cy + 2.0f), ui::rgba(ui::kTextDim), msg2);
    ImGui::Dummy(inner);
  }
  ImGui::EndChild();
  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor(2);
  if (has_path) {
    ImGui::PushStyleColor(ImGuiCol_Text, ui::vec4(ui::kTextDim));
    ImGui::TextWrapped("ไฟล์ล่าสุด: %s", core_->preview_path().c_str());
    ImGui::PopStyleColor();
  }
  group_end();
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

  const BadgeStyle badge = bot_status_badge(core_->status() == GuiStatus::Running,
                                            core_->status() == GuiStatus::Stopping);
  const ImVec2 tsize = ImGui::CalcTextSize(badge.label.c_str());
  const float bw = tsize.x + 32.0f;
  const float bh = tsize.y + 14.0f;
  const ImVec2 bmin(right_x - bw, top_y + 4.0f);
  const ImVec2 bmax(right_x, bmin.y + bh);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(bmin, bmax, ui::rgba(badge.bg_hex.c_str()), 2.0f);
  dl->AddText(ImVec2(bmin.x + 16.0f, bmin.y + 7.0f), ui::rgba(badge.fg_hex.c_str()),
              badge.label.c_str());
}

void GuiApp::switch_tab(int tab) {
  if (active_tab_ == 1 && tab != 1 && core_->accounts_dirty()) {
    if (!dialogs_.ask_yes_no(
            "บัญชียังไม่บันทึก",
            "มีการแก้ไขรายชื่อบัญชีที่ยังไม่บันทึก — ต้องการออกจากแท็บ 'บัญชี' หรือไม่?")) {
      return;
    }
  }
  active_tab_ = tab;
}

void GuiApp::draw_tab_bar() {
  static const char* kTabs[] = {"หน้าหลัก", "บัญชี", "ตั้งค่า", "เครื่องมือ", "Harvest"};
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(16.0f, 7.0f));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.0f, 0.0f));
  for (int i = 0; i < 5; ++i) {
    if (i > 0) ImGui::SameLine();
    const bool active = active_tab_ == i;
    ImGui::PushStyleColor(ImGuiCol_Button, ui::vec4(active ? ui::kTabSelected : ui::kSurface));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                          ui::vec4(active ? ui::kTabSelected : ui::kTabHovered));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ui::vec4(ui::kTabSelected));
    ImGui::PushStyleColor(ImGuiCol_Text, ui::vec4(active ? ui::kText : ui::kTextDim));
    if (ImGui::Button(kTabs[i]) && i != active_tab_) switch_tab(i);
    ImGui::PopStyleColor(4);
  }
  ImGui::PopStyleVar(2);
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
  const float avail_h = ImGui::GetContentRegionAvail().y;
  const float spacing = ImGui::GetStyle().ItemSpacing.y;
  const float log_h = active_tab_ == 4 ? 88.0f
                                       : std::clamp(avail_h * 0.22f, 130.0f, 170.0f);
  const float content_h = std::max(120.0f, avail_h - log_h - spacing * 2.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(2.0f, 2.0f));
  ImGui::BeginChild("tab_content", ImVec2(0.0f, content_h), ImGuiChildFlags_None,
                    ImGuiWindowFlags_None);
  ImGui::PopStyleVar();
  switch (active_tab_) {
    case 0:
      draw_home();
      break;
    case 1:
      draw_accounts();
      break;
    case 2:
      draw_settings();
      break;
    case 3:
      draw_tools();
      break;
    case 4:
      draw_harvest();
      break;
    default:
      break;
  }
  ImGui::EndChild();
  ImGui::Spacing();
  draw_log_strip(log_h);
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
}

}  // namespace gui
}  // namespace hail_hydra
