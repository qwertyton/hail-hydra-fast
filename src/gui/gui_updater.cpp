#include "gui/gui_updater.h"

#include "core/utf8.h"
#include "core/version.h"

#include <algorithm>
#include <cstdio>
#include <system_error>
#include <utility>
#include <vector>

namespace hail_hydra {
namespace gui {

namespace {

std::wstring quote_arg(const std::wstring& value) {
  return L"\"" + value + L"\"";
}

std::string mb_text(std::uint64_t bytes) {
  char buf[48] = {};
  std::snprintf(buf, sizeof(buf), "%.1f", static_cast<double>(bytes) / (1024.0 * 1024.0));
  return buf;
}

}  // namespace

GuiUpdater::GuiUpdater(std::filesystem::path install_dir)
    : install_dir_(std::move(install_dir)),
      work_dir_(update_work_dir(install_dir_)),
      current_version_(std::string(version())) {
  acquire_workspace();
}

GuiUpdater::~GuiUpdater() { shutdown(); }

void GuiUpdater::acquire_workspace() {
  std::error_code ec;
  std::filesystem::create_directories(work_dir_, ec);
  if (ec) {
    std::lock_guard<std::mutex> lock(mutex_);
    can_update_ = false;
    message_ = "ไม่สามารถเตรียมโฟลเดอร์อัปเดตได้: " + path_to_utf8(work_dir_);
    ++revision_;
    return;
  }
  const auto lock_path = work_dir_ / L"apply.lock";
  HANDLE handle = CreateFileW(lock_path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) {
    const DWORD err = GetLastError();
    std::lock_guard<std::mutex> lock(mutex_);
    if (err == ERROR_SHARING_VIOLATION || err == ERROR_ACCESS_DENIED) {
      update_in_progress_ = true;
      message_ = "กำลังอัปเดตโปรแกรมในโฟลเดอร์นี้อยู่";
    } else {
      can_update_ = false;
      message_ = "จองสิทธิ์อัปเดตไม่สำเร็จ (error " + std::to_string(err) + ")";
    }
    ++revision_;
    return;
  }
  lock_handle_ = handle;

  // Clean leftovers from earlier attempts while holding the workspace lock.
  std::filesystem::directory_iterator it(work_dir_, ec), end;
  for (; !ec && it != end; it.increment(ec)) {
    if (it->path().filename() == L"apply.lock") continue;
    std::error_code remove_ec;
    std::filesystem::remove_all(it->path(), remove_ec);
  }
}

UpdateSnapshot GuiUpdater::snapshot() const {
  UpdateSnapshot snap;
  std::lock_guard<std::mutex> lock(mutex_);
  snap.phase = phase_;
  snap.current_version = current_version_;
  snap.latest_version = latest_version_;
  snap.notes = notes_;
  snap.message = message_;
  snap.progress = progress_;
  snap.has_manifest = manifest_.has_value();
  snap.manual = manual_;
  snap.can_update = can_update_ && !update_in_progress_;
  snap.update_in_progress = update_in_progress_;
  snap.revision = revision_;
  return snap;
}

void GuiUpdater::join_worker() {
  if (worker_.joinable()) worker_.join();
}

void GuiUpdater::shutdown() {
  shutting_down_.store(true);
  cancel_.store(true);
  join_worker();
  if (lock_handle_ != nullptr) {
    CloseHandle(static_cast<HANDLE>(lock_handle_));
    lock_handle_ = nullptr;
  }
}

void GuiUpdater::check(bool manual) {
  join_worker();
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (shutting_down_.load() || !can_update_ || update_in_progress_) return;
    if (phase_ == UpdatePhase::Checking || phase_ == UpdatePhase::Downloading ||
        phase_ == UpdatePhase::Available || phase_ == UpdatePhase::Ready) {
      return;
    }
    cancel_.store(false);
    phase_ = UpdatePhase::Checking;
    manual_ = manual;
    latest_version_.clear();
    notes_.clear();
    message_ = "กำลังตรวจสอบอัปเดต...";
    progress_ = 0.0;
    manifest_.reset();
    ++revision_;
  }
  worker_ = std::jthread([this] { run_check(); });
}

void GuiUpdater::run_check() {
  const HttpTextResult result = http_get_text(utf8_to_wide(kUpdateManifestUrl));
  if (shutting_down_.load() || cancel_.load()) return;
  if (!result.ok) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (result.status == 404) {
      phase_ = UpdatePhase::UpToDate;
      message_ = "ยังไม่มีข้อมูลอัปเดตจาก release ล่าสุด (ไม่พบ update.json)";
    } else {
      phase_ = UpdatePhase::Failed;
      message_ = "ตรวจสอบอัปเดตไม่สำเร็จ: " + result.error;
    }
    ++revision_;
    return;
  }

  UpdateManifest manifest;
  try {
    manifest = parse_update_manifest_text(result.body);
  } catch (const std::exception& e) {
    std::lock_guard<std::mutex> lock(mutex_);
    phase_ = UpdatePhase::Failed;
    message_ = std::string("ข้อมูลอัปเดตไม่ถูกต้อง: ") + e.what();
    ++revision_;
    return;
  }

  std::lock_guard<std::mutex> lock(mutex_);
  if (is_newer_version(manifest, current_version_)) {
    manifest_ = manifest;
    latest_version_ = manifest.version;
    notes_ = manifest.notes;
    phase_ = UpdatePhase::Available;
    message_ = "มีเวอร์ชันใหม่ v" + manifest.version + " พร้อมอัปเดต";
  } else {
    manifest_.reset();
    latest_version_ = manifest.version;
    notes_.clear();
    phase_ = UpdatePhase::UpToDate;
    message_ = "คุณใช้เวอร์ชันล่าสุดแล้ว (v" + current_version_ + ")";
  }
  ++revision_;
}

bool GuiUpdater::start_download() {
  join_worker();
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (shutting_down_.load() || !can_update_ || update_in_progress_) return false;
    const bool retry = phase_ == UpdatePhase::Failed && manifest_.has_value();
    if (phase_ != UpdatePhase::Available && !retry) return false;
    if (!manifest_.has_value()) return false;
    cancel_.store(false);
    phase_ = UpdatePhase::Downloading;
    manual_ = true;
    message_ = "กำลังดาวน์โหลดอัปเดต...";
    progress_ = 0.0;
    payload_dir_.clear();
    ++revision_;
  }
  worker_ = std::jthread([this] { run_download(); });
  return true;
}

void GuiUpdater::set_progress(std::uint64_t received, std::uint64_t total) {
  const double progress =
      total > 0 ? std::min(1.0, static_cast<double>(received) / static_cast<double>(total)) : 0.0;
  std::lock_guard<std::mutex> lock(mutex_);
  if (phase_ != UpdatePhase::Downloading) return;
  progress_ = progress;
  if (total > 0) {
    message_ = "กำลังดาวน์โหลดอัปเดต... " + mb_text(received) + " / " + mb_text(total) + " MB";
  } else {
    message_ = "กำลังดาวน์โหลดอัปเดต... " + mb_text(received) + " MB";
  }
  ++revision_;
}

void GuiUpdater::run_download() {
  UpdateManifest manifest;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!manifest_.has_value()) return;
    manifest = *manifest_;
  }
  const auto fail = [&](const std::string& message) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (shutting_down_.load()) return;
    phase_ = UpdatePhase::Failed;
    progress_ = 0.0;
    message_ = message;
    ++revision_;
  };

  std::error_code ec;
  const auto zip_path = work_dir_ / L"package.zip";
  const auto payload_root = work_dir_ / L"payload";
  std::filesystem::remove_all(payload_root, ec);
  std::filesystem::remove(zip_path, ec);

  const std::wstring url = utf8_to_wide(update_package_url(manifest));
  const HttpDownloadResult dl = http_download_file(
      url, zip_path, manifest.size,
      [this](std::uint64_t received, std::uint64_t total) { set_progress(received, total); },
      [this] { return shutting_down_.load() || cancel_.load(); });
  if (shutting_down_.load()) return;
  if (dl.cancelled) {
    std::lock_guard<std::mutex> lock(mutex_);
    phase_ = UpdatePhase::Available;
    progress_ = 0.0;
    message_ = "ยกเลิกการดาวน์โหลดแล้ว";
    ++revision_;
    return;
  }
  if (!dl.ok) {
    fail("ดาวน์โหลดอัปเดตไม่สำเร็จ: " + dl.error);
    return;
  }

  const auto actual_size = std::filesystem::file_size(zip_path, ec);
  if (ec || actual_size != manifest.size) {
    fail("ไฟล์อัปเดตมีขนาดไม่ถูกต้อง");
    return;
  }
  std::string hash_error;
  const std::string digest = sha256_file_hex(zip_path, &hash_error);
  if (digest.empty()) {
    fail("ตรวจสอบไฟล์อัปเดตไม่สำเร็จ: " + hash_error);
    return;
  }
  if (digest != manifest.sha256) {
    fail("ไฟล์อัปเดตไม่ผ่านการตรวจสอบ SHA-256");
    return;
  }

  std::string extract_error;
  if (!extract_zip_safely(zip_path, payload_root, extract_error)) {
    fail("แตกไฟล์อัปเดตไม่สำเร็จ: " + extract_error);
    return;
  }
  const auto payload_dir = payload_root / L"hail-hydra";
  std::string payload_error;
  if (!validate_update_payload(payload_dir, payload_error)) {
    fail("ไฟล์อัปเดตไม่ครบถ้วน: " + payload_error);
    return;
  }

  std::lock_guard<std::mutex> lock(mutex_);
  if (shutting_down_.load()) return;
  payload_dir_ = payload_dir;
  phase_ = UpdatePhase::Ready;
  progress_ = 1.0;
  message_ = "อัปเดต v" + manifest.version + " พร้อมติดตั้งแล้ว";
  ++revision_;
}

bool GuiUpdater::launch_helper(DWORD gui_pid, DWORD worker_pid, std::string& error) {
  std::filesystem::path payload;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (phase_ != UpdatePhase::Ready || payload_dir_.empty()) {
      error = "ยังไม่มีไฟล์อัปเดตที่พร้อมติดตั้ง";
      return false;
    }
    if (lock_handle_ == nullptr) {
      error = "ไม่สามารถจองสิทธิ์อัปเดตได้";
      return false;
    }
    payload = payload_dir_;
  }
  const auto helper = payload / L"hail-hydra-updater.exe";
  std::error_code ec;
  if (!std::filesystem::is_regular_file(helper, ec)) {
    error = "ไม่พบ hail-hydra-updater.exe ในไฟล์อัปเดต";
    return false;
  }
  const auto work_dir = update_work_dir(install_dir_);
  const auto backup_dir =
      update_backup_dir(install_dir_, local_time_string("%Y%m%d_%H%M%S"));
  const auto log_path = work_dir / L"update.log";

  std::wstring command = quote_arg(helper.wstring());
  const auto add_opt = [&command](const wchar_t* name, const std::wstring& value) {
    command += L" ";
    command += name;
    command += L" ";
    command += quote_arg(value);
  };
  add_opt(L"--install-dir", install_dir_.wstring());
  add_opt(L"--payload", payload.wstring());
  add_opt(L"--staging-root", work_dir.wstring());
  add_opt(L"--backup-root", backup_dir.wstring());
  add_opt(L"--log", log_path.wstring());
  command += L" --wait-pid " + std::to_wstring(gui_pid);
  if (worker_pid != 0) {
    command += L" --wait-worker-pid " + std::to_wstring(worker_pid);
  }
  std::vector<wchar_t> mutable_cmd(command.begin(), command.end());
  mutable_cmd.push_back(L'\0');
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  const BOOL ok = CreateProcessW(helper.c_str(), mutable_cmd.data(), nullptr, nullptr, FALSE,
                                 CREATE_NO_WINDOW, nullptr, work_dir.c_str(), &si, &pi);
  if (!ok) {
    error = "เริ่มตัวช่วยอัปเดตไม่สำเร็จ (error " + std::to_string(GetLastError()) + ")";
    return false;
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
}

}  // namespace gui
}  // namespace hail_hydra
