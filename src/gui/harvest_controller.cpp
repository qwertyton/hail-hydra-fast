#include "gui/harvest_controller.h"

#include "core/config.h"
#include "core/paths.h"
#include "core/time_util.h"
#include "core/utf8.h"
#include "harvest/items.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <system_error>
#include <thread>

namespace hail_hydra {
namespace gui {

namespace {

std::string windows_error_text(DWORD code) {
  wchar_t* buf = nullptr;
  const DWORD n = FormatMessageW(
      FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
      nullptr, code, 0, reinterpret_cast<LPWSTR>(&buf), 0, nullptr);
  std::string msg;
  if (n != 0 && buf != nullptr) {
    msg = wide_to_utf8(std::wstring_view(buf, n));
    if (buf != nullptr) LocalFree(buf);
  }
  while (!msg.empty() && (msg.back() == '\r' || msg.back() == '\n' || msg.back() == ' ')) {
    msg.pop_back();
  }
  if (msg.empty()) return "error " + std::to_string(code);
  return "[WinError " + std::to_string(code) + "] " + msg;
}

bool spawn_worker_process(const std::filesystem::path& exe, const std::filesystem::path& cwd,
                          PROCESS_INFORMATION* pi, std::string* error) {
  std::wstring cmdline = L"\"" + exe.wstring() + L"\" harvest-worker";
  std::vector<wchar_t> cmd(cmdline.begin(), cmdline.end());
  cmd.push_back(L'\0');

  SECURITY_ATTRIBUTES sa{};
  sa.nLength = sizeof(sa);
  sa.bInheritHandle = TRUE;
  HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  if (nul != nullptr && nul != INVALID_HANDLE_VALUE) {
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = nul;
    si.hStdError = nul;
  }
  PROCESS_INFORMATION local{};
  const BOOL ok = CreateProcessW(exe.wstring().c_str(), cmd.data(), nullptr, nullptr, TRUE,
                                 CREATE_NO_WINDOW, nullptr, cwd.wstring().c_str(), &si, &local);
  const DWORD last_error = ok ? 0 : GetLastError();
  if (nul != nullptr && nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
  if (!ok) {
    *error = windows_error_text(last_error);
    return false;
  }
  *pi = local;
  return true;
}

std::string join_strings(const std::vector<std::string>& items, const std::string& sep) {
  std::string out;
  for (size_t i = 0; i < items.size(); ++i) {
    if (i != 0) out += sep;
    out += items[i];
  }
  return out;
}

}  // namespace

HarvestController::HarvestController(Logger& logger) : logger_(logger) {
  paths_ = default_paths();
  paths_.ensure_dirs();
  hcfg_ = load_config(paths_.config());
  if (get_item(hcfg_.selected_item) != nullptr) {
    selected_ = hcfg_.selected_item;
  } else {
    selected_.reset();
  }
  load_fields_from_config();
  next_poll_at_ = now_sec() + 0.15;
}

HarvestController::~HarvestController() {
  if (!closed_) shutdown();
  close_proc_handle();
}

void HarvestController::load_fields_from_config() {
  fields_ = harvest_ui_fields_from_config(hcfg_);
}

std::string HarvestController::selected_text() const {
  const HarvestItem* item = get_item(selected_);
  if (item != nullptr) return "ไอเทมที่เลือก: " + item->label + "  (" + item->id + ")";
  return "ยังไม่ได้เลือกไอเทม (เลือกได้ครั้งละ 1 ไอเทม)";
}

std::string HarvestController::status_label() const {
  return harvest_state_badge(status_state_).label;
}

bool HarvestController::proc_alive() const {
  return proc_ != nullptr && WaitForSingleObject(proc_, 0) == WAIT_TIMEOUT;
}

bool HarvestController::start_enabled() const { return !proc_alive(); }

bool HarvestController::stop_enabled() const { return proc_alive(); }

int HarvestController::proc_exit_code() const {
  if (proc_ == nullptr) return 0;
  DWORD code = 0;
  if (!GetExitCodeProcess(proc_, &code)) return 0;
  return static_cast<int>(code);
}

void HarvestController::close_proc_handle() {
  if (proc_ != nullptr) {
    CloseHandle(proc_);
    proc_ = nullptr;
  }
}

void HarvestController::clear_log() { set_log(""); }

void HarvestController::set_log(const std::string& text) { log_text_ = text; }

void HarvestController::append_log_line(const std::string& line) {
  log_text_ += line;
  log_text_ += '\n';
}

void HarvestController::set_status(const std::string& state, const std::string& message) {
  if (state == status_state_ && message == status_message_) return;
  status_state_ = state;
  status_message_ = message;
}

void HarvestController::select_item(const std::string& item_id) {
  const HarvestItem* item = get_item(item_id);
  if (item == nullptr) return;
  selected_ = item_id;
  hcfg_.selected_item = item_id;
  try {
    save_config(hcfg_, paths_.config());
  } catch (const std::exception& e) {
    append_log_line(std::string("บันทึก config ไม่สำเร็จ: ") + e.what());
  }
}

bool HarvestController::read_fields_into_config(std::string* error) {
  auto err = apply_harvest_ui_fields(hcfg_, fields_);
  if (err) {
    *error = *err;
    return false;
  }
  hcfg_.selected_item = selected_;
  return true;
}

bool HarvestController::save_fields(DialogHost& dialogs) {
  std::string err;
  if (!read_fields_into_config(&err)) {
    dialogs.error("Harvest", err);
    return false;
  }
  try {
    save_config(hcfg_, paths_.config());
  } catch (const std::exception& e) {
    dialogs.error("Harvest", std::string("บันทึก config ไม่สำเร็จ: ") + e.what());
    return false;
  }
  append_log_line("บันทึก config แล้ว");
  return true;
}

void HarvestController::on_start(DialogHost& dialogs) {
  if (proc_alive()) {
    dialogs.warning("Harvest", "Harvest worker กำลังทำงานอยู่แล้ว");
    return;
  }
  const auto old_pid = read_pid(paths_.pid_file());
  if (old_pid && pid_alive(old_pid)) {
    dialogs.warning("Harvest", "มี harvest worker รันอยู่แล้ว (pid " + std::to_string(*old_pid) +
                                   ")\nรอให้หยุดก่อนหรือปิด process เดิมก่อนเริ่มใหม่");
    return;
  }
  std::string err;
  if (!read_fields_into_config(&err)) {
    dialogs.error("Harvest", err);
    return;
  }
  const auto [valid, valid_msg] = require_valid_selection(hcfg_);
  if (!valid) {
    dialogs.warning("Harvest", valid_msg);
    return;
  }
  const auto missing = missing_templates(hcfg_, paths_.templates());
  if (!missing.empty()) {
    const HarvestItem* item = get_item(hcfg_.selected_item);
    const std::string category = item != nullptr ? item->category : "collect";
    std::string msg = "ไม่พบ template ที่จำเป็นสำหรับเริ่มทำงาน:\n";
    for (size_t i = 0; i < missing.size(); ++i) {
      if (i != 0) msg += "\n";
      msg += "  • " + missing[i];
    }
    msg += "\n\nวิธีสร้าง template:\n";
    msg += "  python -m modes.harvest.pick " + missing[0] + " --instance " +
           std::to_string(hcfg_.instance) + "\n";
    msg += "แล้วลากเลือกกรอบในหน้าจอเกม (ภาพจะถูกเก็บใน modes/harvest/templates เท่านั้น)\n";
    msg += "หมวดที่เลือก: " + category;
    dialogs.warning("Harvest — ยังขาด template", msg);
    return;
  }
  try {
    save_config(hcfg_, paths_.config());
  } catch (const std::exception& e) {
    dialogs.error("Harvest", std::string("บันทึก config ไม่สำเร็จ: ") + e.what());
    return;
  }
  clear_stop(paths_);
  {
    std::error_code ec;
    std::filesystem::remove(paths_.status(), ec);
  }
  if (proc_ != nullptr) close_proc_handle();  // stale handle from a finished worker
  const auto exe = app_root() / L"hail-hydra.exe";
  std::error_code fs_ec;
  if (!std::filesystem::is_regular_file(exe, fs_ec)) {
    dialogs.error("Harvest",
                  "ไม่พบ hail-hydra.exe ในโฟลเดอร์เดียวกับ GUI\n"
                  "กรุณา build/copy hail-hydra.exe มาวางข้าง hail-hydra-gui.exe");
    return;
  }
  PROCESS_INFORMATION pi{};
  std::string spawn_err;
  if (!spawn_worker_process(exe, app_root(), &pi, &spawn_err)) {
    dialogs.error("Harvest", "เริ่ม harvest worker ไม่สำเร็จ:\n" + spawn_err);
    return;
  }
  CloseHandle(pi.hThread);
  proc_ = pi.hProcess;
  const DWORD pid = pi.dwProcessId;
  has_stop_requested_ = false;
  stop_requested_at_ = 0.0;
  has_term_requested_ = false;
  term_requested_at_ = 0.0;
  has_log_signature_ = false;
  set_log("");
  const std::string message =
      "เริ่ม worker pid " + std::to_string(pid) + " (instance " + std::to_string(hcfg_.instance) + ")";
  set_status("starting", message);
  append_log_line(message);
  const auto optional_missing = missing_templates(hcfg_, paths_.templates(), true);
  const auto allowed_optional = optional_templates(hcfg_);
  std::vector<std::string> nav_missing;
  for (const auto& name : optional_missing) {
    if (std::find(allowed_optional.begin(), allowed_optional.end(), name) != allowed_optional.end()) {
      nav_missing.push_back(name);
    }
  }
  if (!nav_missing.empty()) {
    append_log_line("หมายเหตุ: ไม่มี template นำทางเสริม (จะข้ามขั้นตอนนั้น): " +
                    join_strings(nav_missing, ", "));
  }
}

void HarvestController::on_stop() {
  const bool alive = proc_alive();
  const auto pid = read_pid(paths_.pid_file());
  if (!alive && !(pid && pid_alive(pid))) {
    set_status("stopped", "ไม่มี harvest worker กำลังทำงาน");
    return;
  }
  request_stop(paths_);
  has_stop_requested_ = true;
  stop_requested_at_ = now_sec();
  set_status("stopping", "กำลังสั่งหยุด harvest worker...");
  append_log_line("ส่งคำสั่งหยุดผ่าน stop.flag");
}

void HarvestController::poll() {
  if (closed_) return;
  const double now = now_sec();
  if (now < next_poll_at_) return;
  poll_once();
  next_poll_at_ = now_sec() + 0.5;
}

void HarvestController::poll_once() {
  if (closed_) return;
  const double now = now_sec();
  const bool alive = proc_alive();
  if (!has_stop_requested_) has_term_requested_ = false;
  if (alive && has_stop_requested_) {
    const double elapsed = now - stop_requested_at_;
    if (elapsed > 8.0 && !has_term_requested_) {
      append_log_line("worker ไม่จบในเวลาที่กำหนด -> terminate process");
      TerminateProcess(proc_, 1);
      has_term_requested_ = true;
      term_requested_at_ = now;
    } else if (has_term_requested_ && now - term_requested_at_ > 4.0) {
      append_log_line("worker ยังไม่จบ -> kill process");
      TerminateProcess(proc_, 1);
      term_requested_at_ = now;
    }
  } else if (!alive) {
    has_stop_requested_ = false;
    has_term_requested_ = false;
  }

  const auto status = read_status(paths_.status());
  if (status) {
    const HarvestStatusView view = harvest_status_view(*status);
    set_status(view.state, view.message);
    if ((view.state == "stopped" || view.state == "error") && has_stop_requested_) {
      has_stop_requested_ = false;
    }
  } else if (proc_ == nullptr) {
    set_status("stopped", "พร้อมทำงาน — เลือกไอเทมแล้วกดเริ่ม Harvest");
  }

  if (proc_ != nullptr && !alive) {
    if (!status) {
      const int code = proc_exit_code();
      set_status(code != 0 ? "error" : "stopped",
                 "harvest worker จบการทำงาน (exit " + std::to_string(code) + ")");
    }
    close_proc_handle();
    has_stop_requested_ = false;
    has_term_requested_ = false;
  }
  poll_log();
}

void HarvestController::poll_log() {
  std::filesystem::path logs_dir;
  try {
    logs_dir = Config::load().logs_path();
  } catch (...) {
    return;
  }
  const auto path = latest_harvest_log(logs_dir);
  if (!path) return;
  std::error_code ec;
  const auto mtime = std::filesystem::last_write_time(*path, ec);
  if (ec) return;
  if (has_log_signature_ && log_signature_path_ == *path && log_signature_mtime_ == mtime) {
    return;
  }
  std::string bytes;
  try {
    bytes = read_file_bytes(*path);
  } catch (...) {
    return;
  }
  if (bytes.empty()) return;
  has_log_signature_ = true;
  log_signature_path_ = *path;
  log_signature_mtime_ = mtime;
  const std::string text = utf8_lossy(bytes);
  const auto lines = tail_lines(text, 80);
  set_log(join_strings(lines, "\n"));
}

void HarvestController::shutdown() {
  if (closed_) return;
  closed_ = true;
  if (proc_alive()) {
    request_stop(paths_);
    const double deadline = now_sec() + 4.0;
    while (now_sec() < deadline && proc_alive()) Sleep(100);
    if (proc_alive()) {
      TerminateProcess(proc_, 1);
      WaitForSingleObject(proc_, 1000);
    }
  }
  close_proc_handle();
}

}  // namespace gui
}  // namespace hail_hydra
