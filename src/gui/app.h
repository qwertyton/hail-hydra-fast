#pragma once

#include "gui/d3d11.h"
#include "gui/gui_core.h"
#include "gui/gui_updater.h"
#include "gui/harvest_controller.h"
#include "gui/log_view.h"
#include "gui/ui_common.h"

#include <windows.h>

#include <imgui.h>

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace hail_hydra {
namespace gui {

void apply_gui_style(float scale);
void apply_dark_titlebar_window(HWND hwnd);

class Win32Dialogs final : public DialogHost {
 public:
  HWND hwnd = nullptr;
  void error(const std::string& title, const std::string& message) override;
  void warning(const std::string& title, const std::string& message) override;
  void info(const std::string& title, const std::string& message) override;
  bool ask_yes_no(const std::string& title, const std::string& message) override;
  std::optional<bool> ask_yes_no_cancel(const std::string& title,
                                        const std::string& message) override;
};

class GuiApp {
 public:
  GuiApp(HWND hwnd, D3D11Renderer& renderer, Win32Dialogs& dialogs,
         std::shared_ptr<GuiCore> core, std::string font_warning);
  ~GuiApp();

  bool init();
  void frame();
  void request_close() { close_requested_ = true; }
  bool should_quit() const { return quit_; }
  void shutdown_final();
  bool threads_detached() const { return threads_detached_; }

 private:
  // close flow
  void process_close();
  void finalize_shutdown();
  void switch_mode(int mode);
  void switch_sub_tab(int sub);
  int current_sub() const;
  void set_current_sub(int sub);

  // main layout
  void draw_root();
  void draw_header();
  void draw_tab_bar();
  void draw_sub_tab_bar();
  void draw_log_strip(float height);

  // tabs
  void draw_home();
  void draw_accounts();
  void draw_account_modals();
  void draw_settings();
  void draw_settings_group(const std::string& group);
  void draw_package_scan_modal();
  void draw_tools();
  void draw_update_tools();
  void draw_harvest();
  void draw_harvest_grid();

  // updater flow
  void process_update_events();
  void handle_update_click();
  void check_update_manual();
  void prompt_update_available(const UpdateSnapshot& snapshot);
  void begin_update_apply();

  // shared widgets / helpers
  void group_begin(const char* id, const char* title, const ImVec2& size,
                   bool allow_scroll = false);
  void group_end();
  float group_height(int rows, float extra = 0.0f) const;
  void draw_switch_combo(const char* id, float width);
  bool colored_button(const char* label, const ImVec2& size, bool enabled,
                      const char* bg_hex, const char* hover_hex, const char* active_hex,
                      const char* off_bg_hex, const char* fg_hex);

  // accounts modal helpers
  void open_account_modal(bool editing, int index);
  void submit_account_modal();

  HWND hwnd_ = nullptr;
  D3D11Renderer& renderer_;
  Win32Dialogs& dialogs_;
  std::shared_ptr<GuiCore> core_;
  std::string font_warning_;

  int active_mode_ = 0;  // 0 = Quest, 1 = Harvest
  int quest_sub_ = 0;    // 0 = Quest, 1 = Accounts, 2 = Settings, 3 = Tools
  int harvest_sub_ = 0;  // 0 = Harvest, 1 = Accounts, 2 = Settings, 3 = Tools
  LogView main_log_view_;
  LogView harvest_log_view_;

  Texture logo_tex_;
  std::unordered_map<std::string, std::unique_ptr<Texture>> harvest_icons_;
  int title_instance_ = -1;

  // updater
  std::unique_ptr<GuiUpdater> updater_;
  std::uint64_t seen_update_revision_ = 0;
  bool update_apply_started_ = false;
  bool update_apply_after_download_ = false;
  bool update_show_error_ = false;
  bool update_show_up_to_date_ = false;
  bool update_prompt_available_ = false;
  double next_update_check_ = 0.0;

  // accounts tab UI state
  int selected_account_ = -1;
  bool account_editing_ = false;
  int account_edit_index_ = -1;
  char account_id_buf_[512] = {};
  char account_pw_buf_[512] = {};
  char account_note_buf_[512] = {};
  std::string account_form_error_;
  bool account_form_focus_ = false;
  char package_scan_filter_[256] = {};
  bool open_account_popup_ = false;
  bool open_delete_popup_ = false;
  int delete_index_ = -1;
  std::string delete_prompt_;

  std::string harvest_hint_;

  // close / shutdown
  bool close_requested_ = false;
  int close_phase_ = 0;  // 0 = none, 1 = waiting for bot worker
  double close_deadline_ = 0.0;
  bool quit_ = false;
  bool harvest_shutdown_done_ = false;
  bool final_shutdown_done_ = false;
  bool threads_detached_ = false;
  double start_time_ = 0.0;
  bool second_titlebar_done_ = false;
};

}  // namespace gui
}  // namespace hail_hydra
