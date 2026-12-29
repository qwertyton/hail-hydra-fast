#include "gui/gui_core.h"

#include "core/imgio.h"
#include "core/paths.h"
#include "core/screenshots.h"
#include "core/state.h"
#include "core/time_util.h"
#include "core/utf8.h"
#include "gui/harvest_controller.h"

#include <windows.h>
#include <shellapi.h>

#include <fstream>
#include <system_error>

namespace hail_hydra {
namespace gui {

namespace {

std::string exception_message(const std::exception& e) {
  std::string msg = e.what();
  if (msg.empty()) msg = "exception";
  return msg;
}

bool json_truthy(const Json& v) {
  if (v.is_null()) return false;
  if (v.is_boolean()) return v.get<bool>();
  if (v.is_number_integer()) return v.get<long long>() != 0;
  if (v.is_number_unsigned()) return v.get<unsigned long long>() != 0;
  if (v.is_number_float()) return v.get<double>() != 0.0;
  if (v.is_string()) return !v.get<std::string>().empty();
  if (v.is_array() || v.is_object()) return !v.empty();
  return true;
}

bool same_accounts_data(const std::vector<Account>& a, const std::vector<Account>& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (a[i].id != b[i].id || a[i].password != b[i].password || a[i].note != b[i].note) {
      return false;
    }
  }
  return true;
}

}  // namespace

// ------------------------------------------------------------------ lifecycle

GuiCore::GuiCore(DialogHost& dialogs, std::shared_ptr<BotRunBackend> bot_backend,
                 std::shared_ptr<ToolBackend> tool_backend)
    : bot_backend_(bot_backend ? std::move(bot_backend) : make_real_bot_backend()),
      tool_backend_(tool_backend ? std::move(tool_backend) : make_real_tool_backend()) {
  Config cfg = Config::load();
  instance_ = cfg.instance;
  const auto log_file = cfg.logs_path() / daily_log_file_name("bot");
  logger_.configure_file(log_file, false);
  logger_.add_sink([this](LogLevel level, std::string_view line) {
    GuiEvent ev;
    ev.kind = EventKind::Log;
    ev.level = level;
    ev.text = std::string(line);
    push_event(std::move(ev));
  });

  accounts_path_ = active_accounts_txt_path();
  refresh_state_ui();
  load_accounts_from_disk(dialogs, true);
  fill_settings_fields(cfg);
  refresh_switch_combo();
  refresh_state_ui();
  harvest_ = std::make_unique<HarvestController>(logger_);
  last_tick_time_ = now_sec();
}

GuiCore::~GuiCore() {
  if (harvest_) harvest_->shutdown();
  harvest_.reset();
  stop_notepad_threads();
  logger_.clear_sinks();
  if (worker_thread_.joinable()) worker_thread_.join();
  if (tool_thread_.joinable()) tool_thread_.join();
  if (scan_thread_.joinable()) scan_thread_.join();
}

HarvestController& GuiCore::harvest() { return *harvest_; }

const HarvestController& GuiCore::harvest() const { return *harvest_; }

void GuiCore::push_event(GuiEvent event) {
  std::lock_guard<std::mutex> lock(queue_mutex_);
  queue_.push_back(std::move(event));
}

void GuiCore::push_phase(const std::string& phase) {
  GuiEvent ev;
  ev.kind = EventKind::Phase;
  ev.text = phase;
  push_event(std::move(ev));
}

void GuiCore::push_error(const std::string& message) {
  GuiEvent ev;
  ev.kind = EventKind::Error;
  ev.text = message;
  push_event(std::move(ev));
}

void GuiCore::append_log(const DisplayLogLine& line) {
  log_lines_.push_back(GuiLogLine{line.tag, line.text});
  if (log_lines_.size() > 2000) {
    log_lines_.erase(log_lines_.begin(),
                     log_lines_.begin() + static_cast<std::ptrdiff_t>(log_lines_.size() - 1500));
  }
}

// ------------------------------------------------------------------ queue / state

void GuiCore::poll_queue(DialogHost& dialogs) {
  for (;;) {
    GuiEvent ev;
    {
      std::lock_guard<std::mutex> lock(queue_mutex_);
      if (queue_.empty()) break;
      ev = std::move(queue_.front());
      queue_.pop_front();
    }
    switch (ev.kind) {
      case EventKind::Log:
        append_log(format_gui_log_line(ev.level, ev.text));
        break;
      case EventKind::Phase:
        phase_ = ev.text;
        break;
      case EventKind::Error:
        dialogs.error("บอทหยุดทำงาน", ev.text);
        break;
      case EventKind::Finished:
        on_bot_finished();
        break;
      case EventKind::ToolDone:
        on_tool_done(dialogs, ev.label, ev.outcome);
        break;
      case EventKind::ScanDone: {
        if (scan_thread_.joinable() && scan_thread_.get_id() != std::this_thread::get_id()) {
          scan_thread_.join();
        }
        scan_thread_ = std::jthread();
        scan_busy_ = false;
        scan_result_ = std::move(ev.scan);
        if (scan_result_.ok) {
          logger_.info("bot.gui", "สแกน package: สำเร็จ (" +
                                      std::to_string(scan_result_.packages.size()) +
                                      " รายการ)");
          scan_result_ready_ = true;
        } else {
          logger_.error("bot.gui", "สแกน package: ไม่สำเร็จ — " + scan_result_.message);
          dialogs.error("สแกน package ไม่สำเร็จ", scan_result_.message);
        }
        break;
      }
      case EventKind::NotepadClosed:
        if (!accounts_dirty_) load_accounts_from_disk(dialogs, true);
        break;
    }
  }
}

void GuiCore::tick() {
  const double now = now_sec();
  if (now - last_tick_time_ >= 1.0) {
    last_tick_time_ = now;
    refresh_state_ui();
  }
}

std::string GuiCore::elapsed_text() const {
  if ((status_ == GuiStatus::Running || status_ == GuiStatus::Stopping) && run_started_) {
    const double elapsed = now_sec() - *run_started_;
    return format_elapsed(elapsed > 0 ? elapsed : 0.0);
  }
  return "—";
}

// ------------------------------------------------------------------ run bot

void GuiCore::start_bot(const Config& cfg, std::optional<int> max_cycles,
                        std::optional<int> switch_index) {
  if (status_ != GuiStatus::Idle || tool_busy_ || scan_busy_) return;
  status_ = GuiStatus::Running;
  run_started_ = now_sec();
  auto cancel = std::make_shared<std::atomic<bool>>(false);
  cancel_ = cancel;
  phase_ = "กำลังเตรียมเริ่ม...";
  auto self = shared_from_this();
  auto backend = bot_backend_;
  const std::string task = "quest";
  worker_running_.store(true);
  worker_thread_ = std::jthread(
      [self, backend, cfg, task, max_cycles, switch_index, cancel]() {
        BotCallbacks cb;
        cb.cancel_requested = [cancel]() { return cancel->load(); };
        cb.set_phase = [self](const std::string& p) { self->push_phase(p); };
        cb.set_active_bot = [self](std::shared_ptr<IBotControl> bot) {
          std::lock_guard<std::mutex> lock(self->bot_mutex_);
          self->active_bot_ = std::move(bot);
        };
        try {
          backend->run(cfg, task, max_cycles, switch_index, self->logger_, cb);
        } catch (const std::exception& e) {
          const std::string msg = exception_message(e);
          self->logger_.error("bot.gui", "บอทหยุดทำงาน: " + msg);
          self->push_error(msg);
        } catch (...) {
          const std::string msg = "unknown error";
          self->logger_.error("bot.gui", "บอทหยุดทำงาน: " + msg);
          self->push_error(msg);
        }
        cb.set_active_bot(nullptr);
        if (cancel->load()) self->logger_.info("bot.gui", "หยุดบอทแล้ว");
        GuiEvent finished;
        finished.kind = EventKind::Finished;
        self->push_event(std::move(finished));
        self->worker_running_.store(false);
      });
}

void GuiCore::on_start(DialogHost& dialogs) {
  if (status_ != GuiStatus::Idle || tool_busy_ || scan_busy_) return;
  if (!ensure_accounts_saved(dialogs)) return;
  if (all_accounts_are_examples(accounts_)) {
    if (!dialogs.ask_yes_no("ดูเหมือนข้อมูลตัวอย่าง",
                            "รายชื่อบัญชียังเป็นข้อมูลตัวอย่าง (your_id_or_email)\n"
                            "ต้องการเริ่มบอทต่อหรือไม่?")) {
      return;
    }
  }
  std::optional<int> max_cycles;
  if (run_mode_ == "cycles") {
    const auto parsed = parse_run_cycles(cycles_text_);
    if (!parsed) {
      dialogs.error("จำนวนรอบไม่ถูกต้อง", "กรุณาใส่จำนวนรอบเป็นจำนวนเต็มตั้งแต่ 1 ขึ้นไป");
      return;
    }
    max_cycles = *parsed;
  }
  try {
    const Config cfg = Config::load();
    const std::string cycles_text =
        max_cycles ? (std::to_string(*max_cycles) + " รอบ") : std::string("รันต่อเนื่อง");
    logger_.info("bot.gui", "เริ่มบอท (task quest, " + cycles_text + ")");
    start_bot(cfg, max_cycles, std::nullopt);
  } catch (const std::exception& e) {
    dialogs.error("เริ่มบอทไม่สำเร็จ", e.what());
  }
}

void GuiCore::on_stop() {
  if (status_ != GuiStatus::Running) return;
  status_ = GuiStatus::Stopping;
  phase_ = "กำลังหยุด... รอให้ขั้นตอนปัจจุบันจบ";
  auto cancel = cancel_;
  if (cancel) cancel->store(true);
  std::shared_ptr<IBotControl> bot;
  {
    std::lock_guard<std::mutex> lock(bot_mutex_);
    bot = active_bot_;
  }
  if (bot) {
    try {
      bot->request_stop();
    } catch (...) {
    }
  }
  logger_.info("bot.gui", "ได้รับคำสั่งหยุด — กำลังหยุดบอท...");
}

void GuiCore::on_bot_finished() {
  {
    std::lock_guard<std::mutex> lock(bot_mutex_);
    active_bot_.reset();
  }
  if (worker_thread_.joinable() &&
      worker_thread_.get_id() != std::this_thread::get_id()) {
    worker_thread_.join();
  }
  worker_thread_ = std::jthread();
  cancel_.reset();
  status_ = GuiStatus::Idle;
  run_started_.reset();
  phase_ = "พร้อมเริ่ม";
  refresh_state_ui();
}

// ------------------------------------------------------------------ accounts

void GuiCore::after_accounts_changed() {
  refresh_switch_combo();
  refresh_state_ui();
}

std::filesystem::path GuiCore::active_accounts_txt_path() const {
  return mode_ == GuiMode::Harvest ? harvest_accounts_txt_path() : accounts_txt_path();
}

std::filesystem::path GuiCore::active_state_path() const {
  return mode_ == GuiMode::Harvest ? harvest_state_path() : state_path();
}

void GuiCore::set_mode(GuiMode mode, DialogHost& dialogs) {
  if (mode_ == mode) return;
  mode_ = mode;
  accounts_.clear();
  accounts_dirty_ = false;
  switch_index_ = -1;
  accounts_path_ = active_accounts_txt_path();
  load_accounts_from_disk(dialogs, true);
  refresh_switch_combo();
  refresh_state_ui();
}

bool GuiCore::can_edit_accounts(DialogHost& dialogs) {
  if (status_ != GuiStatus::Idle || tool_busy_ || scan_busy_) {
    dialogs.info("บอทกำลังทำงาน", "หยุดบอทก่อนแก้ไขรายชื่อบัญชี");
    return false;
  }
  return true;
}

bool GuiCore::load_accounts_from_disk(DialogHost& dialogs, bool notify) {
  std::filesystem::path path;
  try {
    path = mode_ == GuiMode::Harvest ? resolve_accounts_path_in(harvest_dir())
                                     : resolve_accounts_path({});
  } catch (const std::exception&) {
    accounts_path_ = active_accounts_txt_path();
    accounts_.clear();
    accounts_dirty_ = false;
    after_accounts_changed();
    if (notify) {
      logger_.info("bot.gui", "ยังไม่มีไฟล์ " + path_to_utf8(accounts_path_) +
                                  " — เพิ่มบัญชีในแท็บ 'บัญชี' แล้วกดบันทึก");
    }
    return true;
  }
  try {
    auto accounts = load_accounts(path);
    accounts_path_ = path;
    accounts_ = std::move(accounts);
    accounts_dirty_ = false;
    after_accounts_changed();
    if (notify) {
      logger_.info("bot.gui", "โหลดรายชื่อบัญชีแล้ว " + std::to_string(accounts_.size()) +
                                  " บัญชี จาก " + path_to_utf8(accounts_path_));
    }
    return true;
  } catch (const std::exception& e) {
    if (notify) {
      dialogs.error("โหลดรายชื่อบัญชีไม่สำเร็จ",
                    std::string(e.what()) + "\n\nไฟล์: " + path_to_utf8(path));
      logger_.error("bot.gui", std::string("โหลดรายชื่อบัญชีไม่สำเร็จ: ") + e.what());
    }
    return false;
  }
}

bool GuiCore::save_accounts_disk(DialogHost& dialogs) {
  try {
    accounts_path_ = save_accounts(accounts_, accounts_path_);
  } catch (const std::exception& e) {
    dialogs.error("บันทึกรายชื่อบัญชีไม่สำเร็จ", e.what());
    return false;
  }
  accounts_dirty_ = false;
  logger_.info("bot.gui", "บันทึกรายชื่อบัญชีแล้ว " + std::to_string(accounts_.size()) +
                              " บัญชี -> " + path_to_utf8(accounts_path_));
  return true;
}

bool GuiCore::on_account_save(DialogHost& dialogs) {
  if (status_ != GuiStatus::Idle || tool_busy_ || scan_busy_) return false;
  return save_accounts_disk(dialogs);
}

void GuiCore::on_account_reload(DialogHost& dialogs) {
  if (status_ != GuiStatus::Idle || tool_busy_ || scan_busy_) return;
  if (accounts_dirty_ &&
      !dialogs.ask_yes_no("ยืนยัน",
                          "มีการแก้ไขรายชื่อบัญชีที่ยังไม่บันทึก — โหลดใหม่จะทิ้งการแก้ไข "
                          "ต้องการหรือไม่?")) {
    return;
  }
  load_accounts_from_disk(dialogs, true);
}

void GuiCore::spawn_notepad(const std::filesystem::path& path, DialogHost& dialogs) {
  std::wstring cmdline = L"notepad.exe \"" + path.wstring() + L"\"";
  std::vector<wchar_t> cmd(cmdline.begin(), cmdline.end());
  cmd.push_back(L'\0');
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si,
                      &pi)) {
    const DWORD err = GetLastError();
    dialogs.error("เปิด Notepad ไม่สำเร็จ",
                  "CreateProcess failed (error " + std::to_string(err) + ")");
    return;
  }
  CloseHandle(pi.hThread);
  logger_.info("bot.gui", "เปิด " + path_to_utf8(path) +
                              " ด้วย Notepad — แก้ไขเสร็จแล้วกด 'โหลดใหม่' ในแท็บนี้");
  const HANDLE hproc = pi.hProcess;
  notepad_threads_.emplace_back([this, hproc](std::stop_token st) {
    for (;;) {
      if (st.stop_requested()) {
        CloseHandle(hproc);
        return;
      }
      const DWORD wr = WaitForSingleObject(hproc, 50);
      if (wr == WAIT_OBJECT_0) {
        CloseHandle(hproc);
        GuiEvent ev;
        ev.kind = EventKind::NotepadClosed;
        push_event(std::move(ev));
        return;
      }
    }
  });
}

void GuiCore::on_account_notepad(DialogHost& dialogs) {
  if (!can_edit_accounts(dialogs)) return;
  if (accounts_dirty_) {
    const auto ans = dialogs.ask_yes_no_cancel(
        "ยังไม่บันทึก",
        "บันทึกการแก้ไขในหน้าจอก่อนเปิด Notepad หรือไม่?\n"
        "(ถ้าไม่บันทึก การแก้ไขในหน้าจอจะไม่ถูกเขียนลงไฟล์)");
    if (!ans) return;
    if (*ans && !save_accounts_disk(dialogs)) return;
  }
  std::error_code ec;
  if (!std::filesystem::exists(accounts_path_, ec)) {
    std::error_code dir_ec;
    std::filesystem::create_directories(accounts_path_.parent_path(), dir_ec);
    std::ofstream out(accounts_path_, std::ios::binary);
    const std::string content = "# รูปแบบ: id,password,note (บรรทัดละ 1 บัญชี)\n";
    if (!out) {
      dialogs.error("สร้างไฟล์ไม่สำเร็จ", "cannot create " + path_to_utf8(accounts_path_));
      return;
    }
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    if (!out) {
      dialogs.error("สร้างไฟล์ไม่สำเร็จ", "cannot write " + path_to_utf8(accounts_path_));
      return;
    }
  }
  spawn_notepad(accounts_path_, dialogs);
}

void GuiCore::add_account(const Account& account) {
  accounts_.push_back(account);
  accounts_dirty_ = true;
  after_accounts_changed();
}

void GuiCore::edit_account(int index, const Account& account) {
  if (index < 0 || index >= static_cast<int>(accounts_.size())) return;
  accounts_[static_cast<size_t>(index)] = account;
  accounts_dirty_ = true;
  after_accounts_changed();
}

void GuiCore::delete_account(int index) {
  if (index < 0 || index >= static_cast<int>(accounts_.size())) return;
  accounts_.erase(accounts_.begin() + index);
  accounts_dirty_ = true;
  after_accounts_changed();
}

void GuiCore::move_account(int index, int delta) {
  if (index < 0 || index >= static_cast<int>(accounts_.size())) return;
  const int new_index = index + delta;
  if (new_index < 0 || new_index >= static_cast<int>(accounts_.size())) return;
  std::swap(accounts_[static_cast<size_t>(index)], accounts_[static_cast<size_t>(new_index)]);
  accounts_dirty_ = true;
  after_accounts_changed();
}

std::string GuiCore::accounts_header_text() const {
  std::error_code ec;
  const bool exists = std::filesystem::exists(accounts_path_, ec);
  return gui::accounts_header_text(accounts_path_, exists, accounts_.size());
}

std::string GuiCore::accounts_dirty_text() const {
  return gui::accounts_dirty_text(accounts_dirty_);
}

std::string GuiCore::switch_combo_text() const {
  if (switch_index_ < 0 || switch_index_ >= static_cast<int>(accounts_.size())) return {};
  return std::to_string(switch_index_ + 1) + ". " + accounts_[static_cast<size_t>(switch_index_)].id;
}

void GuiCore::refresh_switch_combo() {
  if (accounts_.empty()) {
    switch_index_ = -1;
    return;
  }
  if (switch_index_ < 0 || switch_index_ >= static_cast<int>(accounts_.size())) {
    switch_index_ = default_switch_index(accounts_, done_ids_);
  }
}

void GuiCore::set_switch_index(int index) {
  if (index < 0 || index >= static_cast<int>(accounts_.size())) return;
  switch_index_ = index;
}

bool GuiCore::ensure_accounts_saved(DialogHost& dialogs) {
  if (accounts_dirty_) {
    const auto ans = dialogs.ask_yes_no_cancel(
        "บัญชียังไม่บันทึก",
        "มีการแก้ไขรายชื่อบัญชีที่ยังไม่บันทึก\nต้องการบันทึกก่อนเริ่มบอทหรือไม่?");
    if (!ans) return false;
    if (*ans) {
      if (!save_accounts_disk(dialogs)) return false;
    } else {
      std::error_code ec;
      if (std::filesystem::exists(accounts_path_, ec)) {
        if (!load_accounts_from_disk(dialogs, true)) return false;
      } else {
        dialogs.warning("ยังไม่มีไฟล์บัญชี",
                        "ไม่พบไฟล์ " + path_to_utf8(accounts_path_) +
                            "\nกรุณาเพิ่มบัญชีในแท็บ 'บัญชี' แล้วกด 'บันทึก' ก่อนเริ่มบอท");
        return false;
      }
    }
  } else {
    std::error_code ec;
    if (std::filesystem::exists(accounts_path_, ec)) {
      try {
        auto accounts = load_accounts(accounts_path_);
        const bool changed = !same_accounts_data(accounts, accounts_);
        accounts_ = std::move(accounts);
        if (changed) after_accounts_changed();
      } catch (const std::exception& e) {
        dialogs.error("โหลดรายชื่อบัญชีไม่สำเร็จ",
                      std::string(e.what()) + "\n\nไฟล์: " + path_to_utf8(accounts_path_));
        return false;
      }
    }
  }
  if (accounts_.empty()) {
    dialogs.warning("ยังไม่มีรายชื่อบัญชี",
                    "ยังไม่มีบัญชีในรายการ\nไปที่แท็บ 'บัญชี' เพื่อเพิ่มบัญชี "
                    "หรือกด 'เปิดใน Notepad' แล้วแก้ไขไฟล์ จากนั้นกด 'โหลดใหม่'");
    pending_tab_ = 2;  // Accounts tab
    return false;
  }
  return true;
}

bool GuiCore::confirm_close_accounts(DialogHost& dialogs) {
  if (!accounts_dirty_) return true;
  const auto ans = dialogs.ask_yes_no_cancel(
      "บัญชียังไม่บันทึก",
      "มีการแก้ไขรายชื่อบัญชีที่ยังไม่บันทึก — บันทึกก่อนปิดหรือไม่?");
  if (!ans) return false;
  if (*ans && !save_accounts_disk(dialogs)) return false;
  return true;
}

// ------------------------------------------------------------------ settings

void GuiCore::fill_settings_fields(const Config& cfg) {
  setting_values_ = values_from_config(cfg);
}

void GuiCore::on_settings_save(DialogHost& dialogs) {
  if (status_ != GuiStatus::Idle || tool_busy_ || scan_busy_) return;
  Config cfg;
  try {
    const Config base = Config::load();
    cfg = settings_from_values(setting_values_, base);
  } catch (const SettingsError& e) {
    dialogs.error("ค่าไม่ถูกต้อง", e.what());
    return;
  } catch (const std::exception& e) {
    dialogs.error("บันทึกการตั้งค่าไม่สำเร็จ", e.what());
    return;
  }
  try {
    const auto path = cfg.save();
    instance_ = cfg.instance;
    logger_.info("bot.gui", "บันทึกการตั้งค่าแล้ว -> " + path_to_utf8(path));
    settings_status_ = "บันทึก config.json แล้ว — มีผลเมื่อเริ่มบอทรอบถัดไป";
  } catch (const std::exception& e) {
    dialogs.error("บันทึกการตั้งค่าไม่สำเร็จ", e.what());
  }
}

void GuiCore::on_settings_reset(DialogHost& dialogs) {
  if (status_ != GuiStatus::Idle || tool_busy_ || scan_busy_) return;
  if (!dialogs.ask_yes_no("ยืนยัน",
                          "ตั้งค่าทั้งหมดในหน้าจอกลับเป็นค่าเริ่มต้น?\n"
                          "(ยังไม่ถูกบันทึกลง config.json จนกว่าจะกด 'บันทึกการตั้งค่า')")) {
    return;
  }
  fill_settings_fields(Config());
  settings_status_ = "ตั้งเป็นค่าเริ่มต้นในหน้าจอแล้ว — ยังไม่บันทึก";
}

// ------------------------------------------------------------------ package scan

void GuiCore::on_scan_packages(DialogHost& dialogs) {
  if (!scan_packages_enabled()) return;
  Config cfg;
  try {
    const Config base = Config::load();
    cfg = settings_from_values(setting_values_, base);
  } catch (const std::exception& e) {
    dialogs.error("สแกน package ไม่สำเร็จ", e.what());
    return;
  }
  scan_busy_ = true;
  scan_result_ = PackageScanResult{};
  scan_result_ready_ = false;
  logger_.info("bot.gui", "เริ่ม: สแกน package ...");
  auto self = shared_from_this();
  scan_thread_ = std::jthread([self, cfg]() {
    PackageScanResult result;
    try {
      result = self->tool_backend_->scan_packages(cfg);
    } catch (const std::exception& e) {
      result = PackageScanResult{};
      result.ok = false;
      result.message = exception_message(e);
    } catch (...) {
      result = PackageScanResult{};
      result.ok = false;
      result.message = "unknown error";
    }
    GuiEvent ev;
    ev.kind = EventKind::ScanDone;
    ev.scan = std::move(result);
    self->push_event(std::move(ev));
  });
}

// ------------------------------------------------------------------ tools

void GuiCore::start_tool(const std::string& label,
                         std::function<ToolOutcome(Logger& logger)> fn) {
  if (status_ != GuiStatus::Idle || tool_busy_ || scan_busy_) return;
  tool_busy_ = true;
  logger_.info("bot.gui", "เริ่ม: " + label + " ...");
  auto self = shared_from_this();
  tool_thread_ = std::jthread([self, label, fn = std::move(fn)]() mutable {
    ToolOutcome outcome;
    try {
      outcome = fn(self->logger());
    } catch (const std::exception& e) {
      outcome = ToolOutcome{};
      outcome.ok = false;
      outcome.message = exception_message(e);
    } catch (...) {
      outcome = ToolOutcome{};
      outcome.ok = false;
      outcome.message = "unknown error";
    }
    GuiEvent ev;
    ev.kind = EventKind::ToolDone;
    ev.label = label;
    ev.outcome = std::move(outcome);
    self->push_event(std::move(ev));
  });
}

void GuiCore::on_tool_done(DialogHost& dialogs, const std::string& label,
                           const ToolOutcome& outcome) {
  if (tool_thread_.joinable() && tool_thread_.get_id() != std::this_thread::get_id()) {
    tool_thread_.join();
  }
  tool_thread_ = std::jthread();
  tool_busy_ = false;
  if (outcome.ok) {
    logger_.info("bot.gui", label + ": สำเร็จ");
    tool_result_ = outcome.message;
  } else {
    logger_.error("bot.gui", label + ": ไม่สำเร็จ — " + outcome.message);
    tool_result_ = "ไม่สำเร็จ: " + outcome.message;
    dialogs.error(label + " ไม่สำเร็จ", outcome.message);
  }
  if (label == "รีเซ็ตสถานะ") refresh_state_ui();
}

void GuiCore::on_tool_info(DialogHost&) {
  if (!tools_available()) return;
  tool_result_ = "กำลังตรวจสอบระบบ ...";
  auto self = shared_from_this();
  start_tool("ตรวจสอบระบบ", [self](Logger&) {
    const Config cfg = Config::load();
    return self->tool_backend_->info(cfg);
  });
}

void GuiCore::on_tool_launch(DialogHost&) {
  if (!tools_available()) return;
  auto self = shared_from_this();
  start_tool("เปิด MuMu", [self](Logger&) {
    const Config cfg = Config::load();
    return self->tool_backend_->launch(cfg);
  });
}

void GuiCore::on_tool_start_game(DialogHost&) {
  if (!tools_available()) return;
  auto self = shared_from_this();
  start_tool("เปิดเกม", [self](Logger&) {
    const Config cfg = Config::load();
    return self->tool_backend_->start_game(cfg);
  });
}

void GuiCore::on_tool_screenshot(DialogHost&) {
  if (!tools_available()) return;
  auto self = shared_from_this();
  start_tool("แคปหน้าจอ", [self](Logger& logger) {
    const Config cfg = Config::load();
    return self->tool_backend_->screenshot(cfg, logger);
  });
}

void GuiCore::on_tool_open_screenshots(DialogHost& dialogs) {
  try {
    const Config cfg = Config::load();
    const auto path = cfg.screenshots_path();
    const HINSTANCE res = ShellExecuteW(nullptr, L"open", path.wstring().c_str(), nullptr,
                                        nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(res) <= 32) {
      dialogs.error("เปิดโฟลเดอร์ไม่สำเร็จ", "cannot open " + path_to_utf8(path));
      return;
    }
    logger_.info("bot.gui", "เปิดโฟลเดอร์ screenshots: " + path_to_utf8(path));
  } catch (const std::exception& e) {
    dialogs.error("เปิดโฟลเดอร์ไม่สำเร็จ", e.what());
  }
}

void GuiCore::on_tool_clean_screenshots(DialogHost& dialogs) {
  if (!tools_available()) return;
  if (!dialogs.ask_yes_no("ยืนยันการล้าง",
                          "ลบไฟล์ภาพทั้งหมดในโฟลเดอร์ screenshots/?\n"
                          "(ยกเว้น .gitkeep — ลบแล้วกู้คืนไม่ได้)")) {
    return;
  }
  start_tool("ล้าง screenshots", [](Logger&) {
    const Config cfg = Config::load();
    const CleanScreenshotsResult res = clean_all_screenshots(cfg.screenshots_path());
    ToolOutcome out;
    out.ok = true;
    out.message = "ลบภาพหน้าจอแล้ว " + std::to_string(res.removed) + " ไฟล์ (เหลือ " +
                  std::to_string(res.left) + " ไฟล์)";
    return out;
  });
}

void GuiCore::on_tool_reset_state(DialogHost& dialogs) {
  if (!tools_available()) return;
  const auto state_file = active_state_path();
  const auto accounts_file = active_accounts_txt_path();
  if (!dialogs.ask_yes_no("ยืนยันการรีเซ็ตสถานะ",
                          "รีเซ็ตสถานะ " + std::string(mode_ == GuiMode::Harvest ? "Harvest" : "Quest") +
                              "?\nลบ " + path_to_utf8(state_file.filename()) +
                              " (บัญชีที่ทำเสร็จ/ความคืบหน้า) — จะเริ่มจากบัญชีแรก "
                              "(id 1) ใน " + path_to_utf8(accounts_file.filename()) + " ใหม่")) {
    return;
  }
  start_tool("รีเซ็ตสถานะ", [state_file, accounts_file](Logger&) {
    ToolOutcome out;
    out.ok = true;
    const auto path = state_file;
    std::error_code ec;
    if (std::filesystem::exists(path, ec)) {
      std::error_code rm_ec;
      std::filesystem::remove(path, rm_ec);
      if (rm_ec) throw std::runtime_error(rm_ec.message());
      out.message = "ลบ state เดิมแล้ว (" + path_to_utf8(path) +
                    ")\nบอทจะเริ่มจากบัญชีแรก (id 1) ใน " + path_to_utf8(accounts_file.filename());
    } else {
      out.message = "ไม่มีไฟล์ state อยู่แล้ว — บอทจะเริ่มจากบัญชีแรก (id 1) ใน " +
                    path_to_utf8(accounts_file.filename());
    }
    return out;
  });
}

void GuiCore::on_tool_switch_account(DialogHost& dialogs) {
  if (!tools_available()) return;
  if (mode_ != GuiMode::Quest) {
    dialogs.info("โหมด Harvest",
                 "การสลับบัญชีเป็นฟีเจอร์ของโหมด Quest\n"
                 "โหมด Harvest แยกบัญชีและสถานะออกจาก Quest แล้ว");
    return;
  }
  const int idx = switch_index_;
  if (idx < 0 || idx >= static_cast<int>(accounts_.size())) {
    dialogs.info("เลือกบัญชี", "กรุณาเลือกบัญชีเป้าหมายก่อน");
    return;
  }
  const Account acc = accounts_[static_cast<size_t>(idx)];
  const std::string num = std::to_string(idx + 1);
  if (done_ids_.count(acc.id) != 0) {
    if (!dialogs.ask_yes_no(
            "บัญชีนี้ทำเสร็จแล้ว",
            "บัญชี #" + num + ": " + acc.id +
                " อยู่ในรายการทำเสร็จแล้ว (done_ids)\n"
                "บอทจะข้ามไปบัญชีถัดไปที่ยังไม่เสร็จ — ต้องการเริ่มหรือไม่?")) {
      return;
    }
  }
  if (!dialogs.ask_yes_no("ยืนยันการสลับบัญชี",
                          "เริ่มสลับไปบัญชี #" + num + ": " + acc.id +
                              "\nแล้วรัน quest ต่อหรือไม่?")) {
    return;
  }
  if (!ensure_accounts_saved(dialogs)) return;
  try {
    const Config cfg = Config::load();
    logger_.info("bot.gui", "เริ่มสลับบัญชีไปยัง #" + num + ": " + acc.id);
    start_bot(cfg, std::nullopt, idx);
  } catch (const std::exception& e) {
    dialogs.error("เริ่มบอทไม่สำเร็จ", e.what());
  }
}

// ------------------------------------------------------------------ state summary

void GuiCore::refresh_state_ui() {
  const Json st = load_state(active_state_path());
  std::set<std::string> done;
  if (st.contains("done_ids") && st["done_ids"].is_array()) {
    for (const auto& item : st["done_ids"]) done.insert(py_str_json(item));
  }
  done_ids_ = std::move(done);

  int idx = -1;
  if (st.contains("current_index")) {
    const Json& ci = st["current_index"];
    if (ci.is_number_integer()) idx = static_cast<int>(ci.get<long long>());
    else if (ci.is_number_unsigned()) idx = static_cast<int>(ci.get<unsigned long long>());
    else if (ci.is_number_float()) idx = static_cast<int>(ci.get<double>());
    else if (ci.is_string()) {
      const auto parsed = parse_py_int64(ci.get<std::string>());
      if (parsed) idx = static_cast<int>(*parsed);
    }
  }
  std::string cur_id;
  if (st.contains("current_id") && json_truthy(st["current_id"])) {
    cur_id = py_str_json(st["current_id"]);
  }
  state_current_ = current_account_text(idx, cur_id);

  size_t done_now = 0;
  for (const auto& a : accounts_) {
    if (done_ids_.count(a.id) != 0) ++done_now;
  }
  state_progress_ = progress_text(done_now, accounts_.size());

  std::string screen;
  if (st.contains("last_screen") && json_truthy(st["last_screen"])) {
    screen = py_str_json(st["last_screen"]);
  }
  state_step_ = screen_label(screen);
}

// ------------------------------------------------------------------ shutdown

void GuiCore::stop_notepad_threads() {
  for (auto& t : notepad_threads_) {
    if (t.joinable()) t.request_stop();
  }
  notepad_threads_.clear();
}

bool GuiCore::detach_remaining_threads() {
  bool leaked = false;
  if (worker_thread_.joinable()) {
    if (worker_running_.load()) {
      worker_thread_.detach();
      leaked = true;
    } else {
      worker_thread_.join();
    }
  }
  if (tool_thread_.joinable()) {
    if (tool_busy_) {
      tool_thread_.detach();
      leaked = true;
    } else {
      tool_thread_.join();
    }
  }
  if (scan_thread_.joinable()) {
    if (scan_busy_) {
      scan_thread_.detach();
      leaked = true;
    } else {
      scan_thread_.join();
    }
  }
  stop_notepad_threads();
  logger_.clear_sinks();
  return leaked;
}

}  // namespace gui
}  // namespace hail_hydra
