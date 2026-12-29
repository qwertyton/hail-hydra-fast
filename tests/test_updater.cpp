#include "core/update.h"
#include "core/update_rules.h"
#include "core/utf8.h"

#include <windows.h>

#include <atomic>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

struct TempDir {
  fs::path path;
  TempDir() {
    static std::atomic<unsigned> counter{0};
    path = fs::temp_directory_path() /
           ("hh_update_test_" + std::to_string(GetCurrentProcessId()) + "_" +
            std::to_string(++counter));
    std::error_code ec;
    fs::remove_all(path, ec);
    fs::create_directories(path, ec);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

void write_text(const fs::path& path, const std::string& text) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  REQUIRE(out.good());
  out << text;
}

std::string read_text(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return {};
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::wstring quote(const fs::path& p) { return L"\"" + p.wstring() + L"\""; }

DWORD run_updater(const std::vector<std::wstring>& args, const fs::path& cwd) {
  const fs::path exe = fs::path(hail_hydra::utf8_to_wide(HAIL_HYDRA_UPDATER_PATH));
  std::wstring command = quote(exe);
  for (const auto& arg : args) {
    command += L" ";
    command += arg;
  }
  std::vector<wchar_t> mutable_cmd(command.begin(), command.end());
  mutable_cmd.push_back(L'\0');
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  const BOOL ok = CreateProcessW(exe.c_str(), mutable_cmd.data(), nullptr, nullptr, FALSE,
                                 CREATE_NO_WINDOW, nullptr, cwd.c_str(), &si, &pi);
  REQUIRE(ok);
  WaitForSingleObject(pi.hProcess, 30000);
  DWORD exit_code = 999;
  GetExitCodeProcess(pi.hProcess, &exit_code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return exit_code;
}

void write_payload_file(const fs::path& payload, const fs::path& install, const char* rel,
                        const std::string& text) {
  write_text(payload / hail_hydra::utf8_to_wide(rel), text);
  write_text(install / hail_hydra::utf8_to_wide(rel), "old:" + std::string(rel));
}

}  // namespace

TEST_CASE("Update semver parsing and comparison") {
  const auto a = hail_hydra::parse_semver("1.2.3");
  REQUIRE(a.has_value());
  CHECK(a->major == 1);
  CHECK(a->minor == 2);
  CHECK(a->patch == 3);
  CHECK(a->str() == "1.2.3");
  CHECK(hail_hydra::parse_semver("v0.9.10").has_value());
  CHECK(hail_hydra::parse_semver("1.2").has_value() == false);
  CHECK(hail_hydra::parse_semver("1.2.3.4").has_value() == false);
  CHECK(hail_hydra::parse_semver("abc").has_value() == false);
  CHECK(hail_hydra::parse_semver("1.2.3-beta").has_value());
  CHECK(hail_hydra::compare_semver(*hail_hydra::parse_semver("1.2.3"),
                                   *hail_hydra::parse_semver("1.2.4")) < 0);
  CHECK(hail_hydra::compare_semver(*hail_hydra::parse_semver("2.0.0"),
                                   *hail_hydra::parse_semver("1.99.99")) > 0);
  CHECK(hail_hydra::compare_semver(*hail_hydra::parse_semver("1.2.3"),
                                   *hail_hydra::parse_semver("1.2.3")) == 0);
}

TEST_CASE("Update manifest validation") {
  const std::string sha(64, 'a');
  hail_hydra::Json j = {
      {"schema", 1},
      {"version", "1.2.0"},
      {"tag", "v1.2.0"},
      {"asset", "hail-hydra-cpp-windows-x64.zip"},
      {"sha256", sha},
      {"size", 12345},
      {"notes", "hello"},
  };
  const auto m = hail_hydra::parse_update_manifest(j);
  CHECK(m.version == "1.2.0");
  CHECK(m.size == 12345);
  CHECK(hail_hydra::update_package_url(m) ==
        "https://github.com/qwertyton/hail-hydra-fast/releases/download/v1.2.0/"
        "hail-hydra-cpp-windows-x64.zip");
  CHECK(hail_hydra::is_newer_version(m, "1.1.0"));
  CHECK_FALSE(hail_hydra::is_newer_version(m, "1.2.0"));
  CHECK_FALSE(hail_hydra::is_newer_version(m, "1.3.0"));
  CHECK_FALSE(hail_hydra::is_newer_version(m, "garbage"));

  auto bad = j;
  bad["schema"] = 2;
  CHECK_THROWS_AS(hail_hydra::parse_update_manifest(bad), std::runtime_error);
  bad = j;
  bad["tag"] = "v9.9.9";
  CHECK_THROWS_AS(hail_hydra::parse_update_manifest(bad), std::runtime_error);
  bad = j;
  bad["sha256"] = "xyz";
  CHECK_THROWS_AS(hail_hydra::parse_update_manifest(bad), std::runtime_error);
  bad = j;
  bad["asset"] = "../evil.zip";
  CHECK_THROWS_AS(hail_hydra::parse_update_manifest(bad), std::runtime_error);
  bad = j;
  bad["size"] = 0;
  CHECK_THROWS_AS(hail_hydra::parse_update_manifest(bad), std::runtime_error);
}

TEST_CASE("Update SHA-256 and safe zip entry rules") {
  TempDir tmp;
  const fs::path file = tmp.path / "abc.txt";
  write_text(file, "abc");
  std::string err;
  CHECK(hail_hydra::sha256_file_hex(file, &err) ==
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

  CHECK(hail_hydra::is_safe_zip_entry("hail-hydra/hail-hydra-gui.exe"));
  CHECK(hail_hydra::is_safe_zip_entry("hail-hydra/assets/icon_hz.png"));
  CHECK_FALSE(hail_hydra::is_safe_zip_entry("../evil.txt"));
  CHECK_FALSE(hail_hydra::is_safe_zip_entry("a/../../evil.txt"));
  CHECK_FALSE(hail_hydra::is_safe_zip_entry("/absolute/path"));
  CHECK_FALSE(hail_hydra::is_safe_zip_entry("C:\\Windows\\evil"));
  CHECK_FALSE(hail_hydra::is_safe_zip_entry(""));
}

TEST_CASE("Update preservation rules") {
  using hail_hydra::update_path_is_preserved;
  CHECK(update_path_is_preserved(L"config.json"));
  CHECK(update_path_is_preserved(L"accounts.txt"));
  CHECK(update_path_is_preserved(L"accounts.json"));
  CHECK(update_path_is_preserved(L"state.json"));
  CHECK(update_path_is_preserved(L"modes\\harvest\\config.json"));
  CHECK(update_path_is_preserved(L"MODES\\HARVEST\\config.json"));
  CHECK(update_path_is_preserved(L"logs\\2026-12-29.log"));
  CHECK(update_path_is_preserved(L"screenshots\\shot.png"));
  CHECK(update_path_is_preserved(L"modes/harvest/status.json"));
  CHECK(update_path_is_preserved(L"modes/harvest/worker.pid"));
  CHECK(update_path_is_preserved(L"modes/harvest/stop.flag"));
  CHECK(update_path_is_preserved(L"modes/harvest/accounts.txt"));
  CHECK(update_path_is_preserved(L"modes\\harvest\\accounts.json"));
  CHECK(update_path_is_preserved(L"modes/harvest/state.json"));
  CHECK_FALSE(update_path_is_preserved(L"hail-hydra-gui.exe"));
  CHECK_FALSE(update_path_is_preserved(L"templates\\popup_close.png"));
  CHECK_FALSE(update_path_is_preserved(L"config.json.bak"));
  CHECK_FALSE(update_path_is_preserved(L"my-notes.txt"));
}

TEST_CASE("Updater helper applies files, preserves user data and backs up old files") {
  TempDir tmp;
  const fs::path install = tmp.path / "install";
  const fs::path payload = tmp.path / "payload";
  const fs::path staging = tmp.path / "staging";
  const fs::path backup = tmp.path / "backup";
  fs::create_directories(install);

  const char* managed[] = {
      "hail-hydra-gui.exe", "hail-hydra.exe", "hail-hydra-updater.exe",
      "bot\\ocr.ps1",       "templates\\a.png", "assets\\icon.png",
  };
  for (const char* rel : managed) write_payload_file(payload, install, rel, std::string("new:") + rel);
  write_text(payload / L"newdir" / L"added.txt", "added");

  // Protected files exist in both old install and payload; the payload copies
  // must be ignored and the existing user data must stay untouched.
  const char* protected_files[] = {
      "config.json", "accounts.txt", "accounts.json", "state.json",
      "modes\\harvest\\config.json", "logs\\today.log", "screenshots\\shot.png",
  };
  for (const char* rel : protected_files) {
    write_text(install / hail_hydra::utf8_to_wide(rel), std::string("user:") + rel);
    write_text(payload / hail_hydra::utf8_to_wide(rel), std::string("SHOULD_NOT_COPY:") + rel);
  }
  write_text(install / L"custom.txt", "custom");

  const std::vector<std::wstring> args = {
      L"--install-dir", quote(install),
      L"--payload", quote(payload),
      L"--staging-root", quote(staging),
      L"--backup-root", quote(backup),
      L"--log", quote(staging / L"update.log"),
      L"--wait-pid", L"999999",
      L"--no-restart",
  };
  CHECK(run_updater(args, tmp.path) == 0);

  for (const char* rel : managed) {
    INFO(rel);
    CHECK(read_text(install / hail_hydra::utf8_to_wide(rel)) == std::string("new:") + rel);
    CHECK(read_text(backup / hail_hydra::utf8_to_wide(rel)) == std::string("old:") + rel);
  }
  for (const char* rel : protected_files) {
    INFO(rel);
    CHECK(read_text(install / hail_hydra::utf8_to_wide(rel)) == std::string("user:") + rel);
  }
  CHECK(read_text(install / L"custom.txt") == "custom");
  CHECK(read_text(install / L"newdir" / L"added.txt") == "added");
  CHECK_FALSE(fs::exists(install / L"hail-hydra-gui.exe.hhnew"));
  CHECK(fs::exists(staging / L"apply.lock"));
}

TEST_CASE("Updater helper snapshots and restores user accounts/state/config") {
  TempDir tmp;
  const fs::path install = tmp.path / "install";
  const fs::path payload = tmp.path / "payload";
  const fs::path staging = tmp.path / "staging";
  const fs::path backup = tmp.path / "backup";
  fs::create_directories(install);

  write_payload_file(payload, install, "hail-hydra-gui.exe", "new gui");
  write_payload_file(payload, install, "hail-hydra-updater.exe", "new updater");
  write_text(install / L"accounts.txt", "user1,pass1\nuser2,pass2\n");
  write_text(install / L"state.json", "{\"current_index\": 1}");
  write_text(install / L"config.json", "{\"user\": true}");
  write_text(install / L"modes" / L"harvest" / L"config.json", "{\"harvest\": true}");
  write_text(install / L"modes" / L"harvest" / L"accounts.txt", "harv,pass\n");
  write_text(install / L"modes" / L"harvest" / L"state.json", "{\"harvest_state\": true}");

  const std::vector<std::wstring> args = {
      L"--install-dir", quote(install),
      L"--payload", quote(payload),
      L"--staging-root", quote(staging),
      L"--backup-root", quote(backup),
      L"--log", quote(staging / L"update.log"),
      L"--no-restart",
  };
  CHECK(run_updater(args, tmp.path) == 0);

  CHECK(read_text(install / L"accounts.txt") == "user1,pass1\nuser2,pass2\n");
  CHECK(read_text(install / L"state.json") == "{\"current_index\": 1}");
  CHECK(read_text(install / L"config.json") == "{\"user\": true}");
  CHECK(read_text(install / L"modes" / L"harvest" / L"config.json") == "{\"harvest\": true}");
  CHECK(read_text(install / L"modes" / L"harvest" / L"accounts.txt") == "harv,pass\n");
  CHECK(read_text(install / L"modes" / L"harvest" / L"state.json") == "{\"harvest_state\": true}");
  CHECK(fs::is_regular_file(backup / L"userdata" / L"modes" / L"harvest" / L"accounts.txt"));
  CHECK(fs::is_regular_file(backup / L"userdata" / L"modes" / L"harvest" / L"state.json"));
  CHECK(fs::is_regular_file(backup / L"userdata" / L"accounts.txt"));
  CHECK(fs::is_regular_file(backup / L"userdata" / L"state.json"));
  CHECK(fs::is_regular_file(backup / L"userdata" / L"config.json"));
}

TEST_CASE("Updater helper rolls back earlier files when a later replacement fails") {
  TempDir tmp;
  const fs::path install = tmp.path / "install";
  const fs::path payload = tmp.path / "payload";
  const fs::path staging = tmp.path / "staging";
  const fs::path backup = tmp.path / "backup";
  fs::create_directories(install);

  write_payload_file(payload, install, "hail-hydra-gui.exe", "new gui");
  write_payload_file(payload, install, "hail-hydra-updater.exe", "new updater");
  write_payload_file(payload, install, "a_first.txt", "new first");
  write_text(payload / L"z_blocked.txt", "new blocked");
  // z_blocked.txt sorts last; a directory at the destination makes it fail.
  fs::create_directories(install / L"z_blocked.txt");
  write_text(install / L"z_blocked.txt" / L"inside.txt", "inside");

  const std::vector<std::wstring> args = {
      L"--install-dir", quote(install),
      L"--payload", quote(payload),
      L"--staging-root", quote(staging),
      L"--backup-root", quote(backup),
      L"--log", quote(staging / L"update.log"),
      L"--no-restart",
  };
  CHECK(run_updater(args, tmp.path) == 1);
  CHECK(read_text(install / L"hail-hydra-gui.exe") == "old:hail-hydra-gui.exe");
  CHECK(read_text(install / L"hail-hydra-updater.exe") == "old:hail-hydra-updater.exe");
  CHECK(read_text(install / L"a_first.txt") == "old:a_first.txt");
  CHECK(fs::is_directory(install / L"z_blocked.txt"));
  CHECK(read_text(install / L"z_blocked.txt" / L"inside.txt") == "inside");
  CHECK_FALSE(fs::exists(install / L"hail-hydra-gui.exe.hhnew"));
  CHECK_FALSE(fs::exists(install / L"hail-hydra-updater.exe.hhnew"));
  CHECK_FALSE(fs::exists(install / L"a_first.txt.hhnew"));
}
