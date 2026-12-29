// hail-hydra-updater.exe — tiny standalone helper that swaps an already
// downloaded and verified payload into the install folder after the GUI exited,
// preserving user data and rolling back if any file replacement fails.

#include "core/update_rules.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {

namespace fs = std::filesystem;

struct Options {
  fs::path install_dir;
  fs::path payload_dir;
  fs::path staging_root;
  fs::path backup_root;
  fs::path log_path;
  DWORD wait_pid = 0;
  DWORD wait_worker_pid = 0;
  bool no_restart = false;
};

std::string to_utf8(std::wstring_view text) {
  if (text.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                    nullptr, 0, nullptr, nullptr);
  if (n <= 0) return {};
  std::string out(static_cast<std::size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n,
                      nullptr, nullptr);
  return out;
}

std::wstring widen_ascii(const std::string& text) {
  return std::wstring(text.begin(), text.end());
}

class Log {
 public:
  explicit Log(fs::path path) : path_(std::move(path)) {}
  void line(const std::wstring& message) {
    if (path_.empty()) return;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t stamp[32] = {};
    swprintf_s(stamp, L"%04u-%02u-%02u %02u:%02u:%02u", st.wYear, st.wMonth, st.wDay, st.wHour,
               st.wMinute, st.wSecond);
    std::ofstream out(path_, std::ios::binary | std::ios::app);
    if (!out) return;
    out << to_utf8(stamp) << " " << to_utf8(message) << "\r\n";
  }

 private:
  fs::path path_;
};

std::string last_error_text(DWORD code) {
  return "Windows error " + std::to_string(code);
}

bool parse_ulong(const wchar_t* text, DWORD& out) {
  if (text == nullptr || *text == L'\0') return false;
  wchar_t* end = nullptr;
  const unsigned long long value = _wcstoui64(text, &end, 10);
  if (end == text || *end != L'\0' || value > 0xFFFFFFFFULL) return false;
  out = static_cast<DWORD>(value);
  return true;
}

bool parse_options(int argc, wchar_t** argv, Options& out, std::wstring& error) {
  for (int i = 1; i < argc; ++i) {
    const std::wstring arg = argv[i];
    auto need_value = [&](const wchar_t* name, fs::path* dst) -> bool {
      if (i + 1 >= argc) {
        error = std::wstring(L"missing value for ") + name;
        return false;
      }
      *dst = fs::path(argv[++i]);
      return true;
    };
    if (arg == L"--install-dir") {
      if (!need_value(L"--install-dir", &out.install_dir)) return false;
    } else if (arg == L"--payload") {
      if (!need_value(L"--payload", &out.payload_dir)) return false;
    } else if (arg == L"--staging-root") {
      if (!need_value(L"--staging-root", &out.staging_root)) return false;
    } else if (arg == L"--backup-root") {
      if (!need_value(L"--backup-root", &out.backup_root)) return false;
    } else if (arg == L"--log") {
      if (!need_value(L"--log", &out.log_path)) return false;
    } else if (arg == L"--wait-pid") {
      if (i + 1 >= argc || !parse_ulong(argv[++i], out.wait_pid)) {
        error = L"invalid --wait-pid";
        return false;
      }
    } else if (arg == L"--wait-worker-pid") {
      if (i + 1 >= argc || !parse_ulong(argv[++i], out.wait_worker_pid)) {
        error = L"invalid --wait-worker-pid";
        return false;
      }
    } else if (arg == L"--no-restart") {
      out.no_restart = true;
    } else {
      error = L"unknown argument: " + arg;
      return false;
    }
  }
  if (out.install_dir.empty() || out.payload_dir.empty() || out.staging_root.empty() ||
      out.backup_root.empty()) {
    error = L"missing required arguments";
    return false;
  }
  if (out.log_path.empty()) out.log_path = out.staging_root / L"update.log";
  return true;
}

bool wait_for_pid_exit(DWORD pid, DWORD timeout_ms, const wchar_t* label, Log& log) {
  if (pid == 0) return true;
  HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
  if (h == nullptr) {
    const DWORD err = GetLastError();
    if (err == ERROR_INVALID_PARAMETER) {
      log.line(std::wstring(L"wait ") + label + L" pid " + std::to_wstring(pid) +
               L": already exited");
      return true;
    }
    log.line(std::wstring(L"wait ") + label + L" pid " + std::to_wstring(pid) +
             L": OpenProcess failed, error " + std::to_wstring(err));
    return false;
  }
  const DWORD waited = WaitForSingleObject(h, timeout_ms);
  CloseHandle(h);
  if (waited == WAIT_OBJECT_0) {
    log.line(std::wstring(L"wait ") + label + L" pid " + std::to_wstring(pid) + L": exited");
    return true;
  }
  log.line(std::wstring(L"wait ") + label + L" pid " + std::to_wstring(pid) + L": timeout");
  return false;
}

bool wait_for_lock(const fs::path& staging_root, DWORD timeout_ms, HANDLE& lock_out,
                   std::wstring& error) {
  std::error_code ec;
  fs::create_directories(staging_root, ec);
  if (ec) {
    error = L"cannot create staging folder";
    return false;
  }
  const fs::path lock_path = staging_root / L"apply.lock";
  const ULONGLONG deadline = GetTickCount64() + timeout_ms;
  for (;;) {
    HANDLE h = CreateFileW(lock_path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
      lock_out = h;
      return true;
    }
    const DWORD err = GetLastError();
    if (err != ERROR_SHARING_VIOLATION && err != ERROR_ACCESS_DENIED) {
      error = L"cannot acquire update lock (" + widen_ascii(last_error_text(err)) + L")";
      return false;
    }
    if (GetTickCount64() >= deadline) {
      error = L"another update is already in progress";
      return false;
    }
    Sleep(100);
  }
}

struct AppliedFile {
  fs::path relative;
  bool existed = false;
};

// ไฟล์ข้อมูลผู้ใช้ที่ต้องอยู่รอดทุกครั้งที่อัปเดต (แม้ payload จะมีไฟล์ชื่อเดียวกันหรือไม่ก็ตาม)
std::vector<fs::path> collect_user_data_files(const fs::path& install_dir) {
  static const wchar_t* kPaths[] = {
      L"config.json",
      L"accounts.txt",
      L"accounts.json",
      L"state.json",
      L"modes\\harvest\\config.json",
      L"modes\\harvest\\status.json",
      L"modes\\harvest\\worker.pid",
      L"modes\\harvest\\stop.flag",
      L"modes\\harvest\\accounts.txt",
      L"modes\\harvest\\accounts.json",
      L"modes\\harvest\\state.json",
  };
  std::vector<fs::path> out;
  for (const wchar_t* p : kPaths) {
    const fs::path rel(p);
    std::error_code ec;
    if (fs::is_regular_file(install_dir / rel, ec)) out.push_back(rel);
  }
  return out;
}

bool snapshot_user_data(const Options& opts, const std::vector<fs::path>& user_files, Log& log) {
  if (user_files.empty()) return true;
  const fs::path root = opts.backup_root / L"userdata";
  for (const fs::path& rel : user_files) {
    const fs::path src = opts.install_dir / rel;
    const fs::path dst = root / rel;
    std::error_code ec;
    fs::create_directories(dst.parent_path(), ec);
    if (ec || !CopyFileW(src.c_str(), dst.c_str(), FALSE)) {
      log.line(L"snapshot user data failed: " + rel.wstring());
      return false;
    }
    log.line(L"snapshot user data: " + rel.wstring());
  }
  return true;
}

bool restore_user_data(const Options& opts, const std::vector<fs::path>& user_files, Log& log) {
  if (user_files.empty()) return true;
  const fs::path root = opts.backup_root / L"userdata";
  bool ok = true;
  for (const fs::path& rel : user_files) {
    const fs::path src = root / rel;
    const fs::path dst = opts.install_dir / rel;
    std::error_code ec;
    fs::create_directories(dst.parent_path(), ec);
    if (ec || !CopyFileW(src.c_str(), dst.c_str(), FALSE)) {
      log.line(L"restore user data failed: " + rel.wstring());
      ok = false;
    } else {
      log.line(L"restored user data: " + rel.wstring());
    }
  }
  return ok;
}

void rollback(const Options& opts, const std::vector<AppliedFile>& applied, Log& log) {
  for (auto it = applied.rbegin(); it != applied.rend(); ++it) {
    const fs::path dest = opts.install_dir / it->relative;
    if (it->existed) {
      const fs::path backup = opts.backup_root / it->relative;
      const fs::path restore = dest.wstring() + L".hhrestore";
      std::error_code ec;
      fs::create_directories(dest.parent_path(), ec);
      if (CopyFileW(backup.c_str(), restore.c_str(), FALSE)) {
        if (MoveFileExW(restore.c_str(), dest.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
          log.line(L"rollback restored " + it->relative.wstring());
        } else {
          log.line(L"rollback failed to restore " + it->relative.wstring());
          DeleteFileW(restore.c_str());
        }
      } else {
        log.line(L"rollback missing backup for " + it->relative.wstring());
      }
    } else {
      if (DeleteFileW(dest.c_str())) {
        log.line(L"rollback removed new file " + it->relative.wstring());
      } else if (GetLastError() != ERROR_FILE_NOT_FOUND) {
        log.line(L"rollback failed to remove " + it->relative.wstring());
      }
    }
  }
}

bool relaunch_gui(const Options& opts, Log& log) {
  const fs::path gui = opts.install_dir / L"hail-hydra-gui.exe";
  std::wstring command = L"\"" + gui.wstring() + L"\"";
  std::vector<wchar_t> mutable_cmd(command.begin(), command.end());
  mutable_cmd.push_back(L'\0');
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  const BOOL ok = CreateProcessW(gui.c_str(), mutable_cmd.data(), nullptr, nullptr, FALSE, 0,
                                 nullptr, opts.install_dir.c_str(), &si, &pi);
  if (!ok) {
    log.line(L"failed to relaunch GUI, error " + std::to_wstring(GetLastError()));
    return false;
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  log.line(L"relaunched GUI");
  return true;
}

void show_error(const std::wstring& message) {
  MessageBoxW(nullptr, message.c_str(), L"Hail Hydra Update", MB_OK | MB_ICONERROR);
}

int run(const Options& opts, Log& log) {
  log.line(L"updater started");
  if (!wait_for_pid_exit(opts.wait_pid, 40000, L"GUI", log)) {
    log.line(L"aborting: GUI did not exit");
    const std::wstring msg = L"อัปเดตไม่สำเร็จ: โปรแกรมเดิมยังไม่ปิด\nกรุณาปิดโปรแกรมแล้วลองอัปเดตอีกครั้ง";
    if (!opts.no_restart) show_error(msg);
    return 1;
  }
  if (!wait_for_pid_exit(opts.wait_worker_pid, 25000, L"worker", log)) {
    log.line(L"aborting: harvest worker did not exit");
    const std::wstring msg =
        L"อัปเดตไม่สำเร็จ: harvest worker ยังไม่หยุด\nกรุณาหยุด harvest แล้วลองอัปเดตอีกครั้ง";
    if (!opts.no_restart) {
      show_error(msg);
      relaunch_gui(opts, log);
    }
    return 1;
  }

  HANDLE lock = INVALID_HANDLE_VALUE;
  std::wstring lock_error;
  if (!wait_for_lock(opts.staging_root, 15000, lock, lock_error)) {
    log.line(L"aborting: " + lock_error);
    if (!opts.no_restart) {
      show_error(L"อัปเดตไม่สำเร็จ: " + lock_error);
      relaunch_gui(opts, log);
    }
    return 1;
  }

  std::wstring error;
  std::vector<fs::path> source_files;
  std::error_code ec;
  if (!fs::is_directory(opts.install_dir, ec)) {
    error = L"ไม่พบโฟลเดอร์โปรแกรม";
  } else if (!fs::is_directory(opts.payload_dir, ec)) {
    error = L"ไม่พบไฟล์อัปเดตที่ดาวน์โหลดไว้";
  } else if (!fs::is_regular_file(opts.payload_dir / L"hail-hydra-gui.exe", ec) ||
             !fs::is_regular_file(opts.payload_dir / L"hail-hydra-updater.exe", ec)) {
    error = L"ไฟล์อัปเดตไม่ครบ (ไม่พบโปรแกรมหรือตัวช่วยอัปเดต)";
  }

  if (error.empty()) {
    fs::recursive_directory_iterator it(opts.payload_dir,
                                        fs::directory_options::skip_permission_denied, ec);
    fs::recursive_directory_iterator end;
    for (; !ec && it != end; it.increment(ec)) {
      std::error_code entry_ec;
      if (it->is_directory(entry_ec)) continue;
      if (!it->is_regular_file(entry_ec)) {
        error = L"ไฟล์อัปเดตมีชนิดที่ไม่รองรับ: " + it->path().wstring();
        break;
      }
      const fs::path rel = fs::relative(it->path(), opts.payload_dir, entry_ec);
      if (entry_ec || rel.empty()) {
        error = L"ไม่สามารถอ่านรายการไฟล์อัปเดตได้";
        break;
      }
      if (hail_hydra::update_path_is_preserved(rel.wstring())) {
        log.line(L"preserve user file in payload: " + rel.wstring());
        continue;
      }
      source_files.push_back(rel);
    }
    if (error.empty() && ec) error = L"ไม่สามารถอ่านไฟล์อัปเดตได้";
  }
  if (error.empty() && source_files.empty()) error = L"ไม่มีไฟล์สำหรับอัปเดต";
  std::sort(source_files.begin(), source_files.end());

  if (error.empty()) {
    fs::create_directories(opts.backup_root, ec);
    if (ec) error = L"ไม่สามารถสร้างโฟลเดอร์สำรองได้";
  }

  const std::vector<fs::path> user_files =
      error.empty() ? collect_user_data_files(opts.install_dir) : std::vector<fs::path>{};
  if (error.empty() && !snapshot_user_data(opts, user_files, log)) {
    error = L"สำรองข้อมูลบัญชี/state ไม่สำเร็จ";
  }

  std::vector<AppliedFile> applied;
  if (error.empty()) {
    log.line(L"applying " + std::to_wstring(source_files.size()) + L" files");
    for (const fs::path& rel : source_files) {
      const fs::path src = opts.payload_dir / rel;
      const fs::path dest = opts.install_dir / rel;
      const fs::path backup = opts.backup_root / rel;
      const fs::path temp = dest.wstring() + L".hhnew";

      fs::create_directories(dest.parent_path(), ec);
      if (ec) {
        error = L"ไม่สามารถสร้างโฟลเดอร์ปลายทางได้: " + dest.parent_path().wstring();
        break;
      }
      const bool existed = fs::exists(dest, ec);
      if (ec) {
        error = L"ตรวจสอบไฟล์ปลายทางไม่สำเร็จ: " + rel.wstring();
        break;
      }
      if (existed) {
        if (!fs::is_regular_file(dest, ec)) {
          error = L"ปลายทางไม่ใช่ไฟล์ปกติ: " + rel.wstring();
          break;
        }
        fs::create_directories(backup.parent_path(), ec);
        if (ec || !CopyFileW(dest.c_str(), backup.c_str(), TRUE)) {
          error = L"สำรองไฟล์เดิมไม่สำเร็จ: " + rel.wstring();
          break;
        }
      } else {
        std::error_code dir_ec;
        fs::create_directories(backup.parent_path(), dir_ec);
      }

      DeleteFileW(temp.c_str());
      if (!CopyFileW(src.c_str(), temp.c_str(), FALSE)) {
        error = L"คัดลอกไฟล์ใหม่ไม่สำเร็จ: " + rel.wstring();
        break;
      }
      if (!MoveFileExW(temp.c_str(), dest.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temp.c_str());
        error = L"แทนที่ไฟล์ไม่สำเร็จ: " + rel.wstring();
        break;
      }
      applied.push_back(AppliedFile{rel, existed});
      log.line(L"replaced " + rel.wstring());
    }
  }

  // คืนไฟล์ข้อมูลผู้ใช้จาก snapshot เสมอหลังอัปเดต (กันบัญชี/state หายทุกกรณี)
  if (error.empty() && !restore_user_data(opts, user_files, log)) {
    error = L"กู้คืนข้อมูลบัญชี/state ไม่สำเร็จ";
  }

  if (!error.empty()) {
    log.line(L"update failed: " + error);
    if (!applied.empty()) {
      log.line(L"rolling back " + std::to_wstring(applied.size()) + L" files");
      rollback(opts, applied, log);
    }
    if (!opts.no_restart) {
      show_error(L"อัปเดตไม่สำเร็จ ระบบได้คืนไฟล์เวอร์ชันเดิมแล้ว\n\n" + error +
                 L"\n\nรายละเอียด: " + opts.log_path.wstring());
      relaunch_gui(opts, log);
    }
    CloseHandle(lock);
    return 1;
  }

  log.line(L"update applied successfully; backup: " + opts.backup_root.wstring());
  CloseHandle(lock);
  if (opts.no_restart) return 0;
  if (!relaunch_gui(opts, log)) {
    show_error(L"อัปเดตสำเร็จแล้ว แต่เปิดโปรแกรมใหม่ไม่สำเร็จ\nกรุณาเปิด hail-hydra-gui.exe ด้วยตนเอง");
    return 2;
  }
  return 0;
}

}  // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
  int argc = 0;
  wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (argv == nullptr) return 1;
  Options opts;
  std::wstring error;
  const bool parsed = parse_options(argc, argv, opts, error);
  LocalFree(argv);
  if (!parsed) {
    if (!opts.no_restart) show_error(L"ตัวช่วยอัปเดตเริ่มทำงานไม่ถูกต้อง: " + error);
    return 1;
  }
  Log log(opts.log_path);
  return run(opts, log);
}
