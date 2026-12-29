// Port of tests/test_gui_flow.py without Tk plus unit tests for the pure
// form/config/accounts/log/harvest logic extracted from gui.py and
// modes/harvest/ui.py (SPEC.md 3.8 / 8 Phase 5).

#include <doctest/doctest.h>

#include "core/accounts.h"
#include "core/config.h"
#include "core/json_util.h"
#include "core/logging.h"
#include "core/paths.h"
#include "core/state.h"
#include "core/utf8.h"
#include "gui/gui_core.h"
#include "gui/harvest_controller.h"
#include "gui/settings_form.h"
#include "harvest/items.h"
#include "harvest/settings.h"
#include "test_utils.h"

#include <opencv2/core.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace hail_hydra;
using namespace hail_hydra::gui;

namespace {

struct RootGuard {
  explicit RootGuard(const fs::path& root) { set_app_root_for_tests(root); }
  ~RootGuard() { set_app_root_for_tests({}); }
  RootGuard(const RootGuard&) = delete;
  RootGuard& operator=(const RootGuard&) = delete;
};

void write_text_file(const fs::path& path, const std::string& text) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary);
  out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

std::string read_all(const fs::path& path) { return read_file_bytes(path); }

struct DialogCall {
  std::string kind;
  std::string title;
  std::string message;
};

struct FakeDialogs final : DialogHost {
  std::vector<DialogCall> errors;
  std::vector<DialogCall> warnings;
  std::vector<DialogCall> infos;
  std::vector<DialogCall> yes_no_calls;
  std::vector<DialogCall> yes_no_cancel_calls;
  bool yes_no_answer = true;
  std::optional<bool> yes_no_cancel_answer = true;

  void error(const std::string& title, const std::string& message) override {
    errors.push_back({"error", title, message});
  }
  void warning(const std::string& title, const std::string& message) override {
    warnings.push_back({"warning", title, message});
  }
  void info(const std::string& title, const std::string& message) override {
    infos.push_back({"info", title, message});
  }
  bool ask_yes_no(const std::string& title, const std::string& message) override {
    yes_no_calls.push_back({"yesno", title, message});
    return yes_no_answer;
  }
  std::optional<bool> ask_yes_no_cancel(const std::string& title,
                                        const std::string& message) override {
    yes_no_cancel_calls.push_back({"yesnocancel", title, message});
    return yes_no_cancel_answer;
  }
};

class FakeBotBackend;

class FakeBotControl final : public IBotControl {
 public:
  explicit FakeBotControl(FakeBotBackend* owner) : owner_(owner) {}
  bool start_account_switch(int target_index, const std::string& reason) override;
  void run_loop(const std::string& task, std::optional<int> max_cycles) override;
  void request_stop() override;

 private:
  FakeBotBackend* owner_;
  std::atomic<bool> stop_requested_{false};
};

class FakeBotBackend final : public BotRunBackend {
 public:
  struct RunCall {
    std::string task;
    std::optional<int> max_cycles;
  };

  void run(const Config&, const std::string& task, std::optional<int> max_cycles,
           std::optional<int> switch_index, Logger&, const BotCallbacks& callbacks) override {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      ++bots_created;
    }
    auto control = std::make_shared<FakeBotControl>(this);
    callbacks.set_active_bot(control);
    if (switch_index) {
      if (!control->start_account_switch(*switch_index, "manual")) {
        callbacks.set_active_bot(nullptr);
        return;
      }
    }
    control->run_loop(task, max_cycles);
    callbacks.set_active_bot(nullptr);
  }

  void record_switch(int index) {
    std::lock_guard<std::mutex> lock(mutex_);
    switch_calls.push_back(index);
  }
  void record_run(const std::string& task, std::optional<int> max_cycles) {
    std::lock_guard<std::mutex> lock(mutex_);
    run_calls.push_back(RunCall{task, max_cycles});
  }
  void record_stop() {
    std::lock_guard<std::mutex> lock(mutex_);
    ++stop_calls;
  }
  int bots_created_count() {
    std::lock_guard<std::mutex> lock(mutex_);
    return bots_created;
  }
  std::vector<RunCall> run_calls_snapshot() {
    std::lock_guard<std::mutex> lock(mutex_);
    return run_calls;
  }
  std::vector<int> switch_calls_snapshot() {
    std::lock_guard<std::mutex> lock(mutex_);
    return switch_calls;
  }
  int stop_calls_snapshot() {
    std::lock_guard<std::mutex> lock(mutex_);
    return stop_calls;
  }

 private:
  std::mutex mutex_;
  int bots_created = 0;
  std::vector<RunCall> run_calls;
  std::vector<int> switch_calls;
  int stop_calls = 0;
};

bool FakeBotControl::start_account_switch(int target_index, const std::string&) {
  owner_->record_switch(target_index);
  return true;
}

void FakeBotControl::run_loop(const std::string& task, std::optional<int> max_cycles) {
  owner_->record_run(task, max_cycles);
  long long remaining = max_cycles ? static_cast<long long>(*max_cycles) : 1000000000LL;
  long long sentinel = 0;
  while (!stop_requested_.load() && sentinel < remaining) {
    ++sentinel;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
}

void FakeBotControl::request_stop() {
  owner_->record_stop();
  stop_requested_.store(true);
}

class FakeToolBackend final : public ToolBackend {
 public:
  ToolOutcome info(const Config&) override {
    ToolOutcome out;
    out.ok = true;
    out.message = "fake info";
    return out;
  }
  ToolOutcome launch(const Config&) override {
    if (fail_launch) {
      ToolOutcome out;
      out.ok = false;
      out.message = fail_message;
      return out;
    }
    ToolOutcome out;
    out.ok = true;
    out.message = "fake launch";
    return out;
  }
  ToolOutcome start_game(const Config&) override {
    ToolOutcome out;
    out.ok = true;
    out.message = "fake start";
    return out;
  }
  ToolOutcome screenshot(const Config&, Logger&) override {
    ToolOutcome out;
    out.ok = true;
    out.message = "แคปหน้าจอ 2x2 -> " + screenshot_path;
    return out;
  }
  PackageScanResult scan_packages(const Config& cfg) override {
    scan_config = cfg;
    if (fail_scan) {
      PackageScanResult out;
      out.ok = false;
      out.message = fail_scan_message;
      return out;
    }
    PackageScanResult out;
    out.ok = true;
    out.packages = scan_packages_list;
    out.foreground = scan_foreground;
    return out;
  }

  bool fail_launch = false;
  std::string fail_message = "boom";
  std::string screenshot_path;
  bool fail_scan = false;
  std::string fail_scan_message = "scan boom";
  std::vector<std::string> scan_packages_list;
  std::string scan_foreground;
  Config scan_config;
};

struct FlowFixture {
  testutil::TempDir tmp;
  RootGuard root;
  FakeDialogs dialogs;
  std::shared_ptr<FakeBotBackend> bot = std::make_shared<FakeBotBackend>();
  std::shared_ptr<FakeToolBackend> tool = std::make_shared<FakeToolBackend>();
  std::shared_ptr<GuiCore> core;

  FlowFixture() : root(tmp.path) {
    write_text_file(tmp.path / "accounts.txt",
                    "user1,pass1,หลัก\nuser2,pass2,สำรอง\n");
    core = std::make_shared<GuiCore>(dialogs, bot, tool);
  }
  ~FlowFixture() { core.reset(); }

  bool wait_until(const std::function<bool()>& predicate, double timeout_sec = 5.0) {
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::duration<double>(timeout_sec);
    for (;;) {
      core->poll_queue(dialogs);
      if (predicate()) return true;
      if (std::chrono::steady_clock::now() >= deadline) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    core->poll_queue(dialogs);
    return predicate();
  }
};

std::string expect_settings_error(const std::map<std::string, std::string>& values) {
  try {
    (void)settings_from_values(values);
  } catch (const SettingsError& e) {
    return e.what();
  }
  return {};
}

std::string single_error(const std::map<std::string, std::string>& values,
                         const std::string& key, const std::string& value) {
  auto vals = values;
  vals[key] = value;
  return expect_settings_error(vals);
}

}  // namespace

// ===========================================================================
// Settings form / config helpers (gui.py values_from_config / settings_from_values)
// ===========================================================================

TEST_CASE("GUI settings: values_from_config formats every field like Python str") {
  const Config cfg;
  const auto values = values_from_config(cfg);
  CHECK(values.at("mumu_dir") == R"(C:\Program Files\Netease\MuMuPlayer)");
  CHECK(values.at("instance") == "0");
  CHECK(values.at("adb_port") == "");
  CHECK(values.at("package") == "com.ggv.roworldsea.aos");
  CHECK(values.at("server_name") == "Stormy Knight");
  CHECK(values.at("server_tabs") == "Prontera, Morroc, Geffen");
  CHECK(values.at("templates_dir") == "templates");
  CHECK(values.at("screenshots_dir") == "screenshots");
  CHECK(values.at("logs_dir") == "logs");
  CHECK(values.at("match_threshold") == "0.82");
  CHECK(values.at("delay_min") == "0.25");
  CHECK(values.at("delay_max") == "0.6");
  CHECK(values.at("sleep_scale") == "0.4");
  CHECK(values.at("check_interval") == "0.3");
  CHECK(values.at("stuck_timeout") == "60.0");
  CHECK(values.at("quest_click_interval") == "2.5");
  CHECK(values.at("quest_click_point") == "230, 285");
  CHECK(values.at("dialogue_skip_point") == "1495, 40");
  CHECK(values.at("screenshots_max_files") == "200");
  CHECK(values.at("screenshots_max_age_days") == "7");
  CHECK(values.at("adb_transport") == "auto");
  CHECK(values.at("foreground_cache_ms") == "0");
  CHECK(values.at("match_threads") == "0");
  CHECK(values.at("ocr_backend") == "auto");

  Config custom;
  custom.adb_port = 7555;
  custom.quest_click_point = {-1, 20};
  custom.dialogue_skip_point = {10, 0};
  custom.screenshots_max_age_days = 0;
  custom.server_tabs = {"Only"};
  const auto cv = values_from_config(custom);
  CHECK(cv.at("adb_port") == "7555");
  CHECK(cv.at("quest_click_point") == "-1, 20");
  CHECK(cv.at("dialogue_skip_point") == "10, 0");
  CHECK(cv.at("screenshots_max_age_days") == "0");
  CHECK(cv.at("server_tabs") == "Only");
}

TEST_CASE("GUI settings: settings_from_values round-trips and parses inputs") {
  const auto defaults = values_from_config(Config());
  const Config round = settings_from_values(defaults);
  CHECK(round.mumu_dir == Config().mumu_dir);
  CHECK(round.instance == 0);
  CHECK_FALSE(round.adb_port.has_value());
  CHECK(round.server_tabs == Config().server_tabs);
  CHECK(round.match_threshold == doctest::Approx(0.82));
  CHECK(round.delay_min == doctest::Approx(0.25));
  CHECK(round.delay_max == doctest::Approx(0.6));
  CHECK(round.sleep_scale == doctest::Approx(0.4));
  CHECK(round.check_interval == doctest::Approx(0.3));
  CHECK(round.stuck_timeout == doctest::Approx(60.0));
  CHECK(round.quest_click_point == std::array<int, 2>{230, 285});
  CHECK(round.quest_click_interval == doctest::Approx(2.5));
  CHECK(round.dialogue_skip_point == std::array<int, 2>{1495, 40});
  CHECK(round.screenshots_max_files == 200);
  CHECK(round.screenshots_max_age_days == 7);
  CHECK(round.adb_transport == "auto");
  CHECK(round.foreground_cache_ms == 0);
  CHECK(round.match_threads == 0);
  CHECK(round.ocr_backend == "auto");

  auto values = defaults;
  values["mumu_dir"] = "  D:/MuMu 10  ";
  values["instance"] = " 3 ";
  values["adb_port"] = " 7555 ";
  values["server_tabs"] = "A, B\nC ,, D";
  values["quest_click_point"] = "10 20";
  values["dialogue_skip_point"] = " -5, -6 ";
  values["match_threshold"] = "0.9";
  values["delay_min"] = "1";
  values["delay_max"] = "1.5";
  values["screenshots_max_files"] = "0";
  values["adb_port"] = "1";
  values["match_threads"] = "0";
  values["unknown_key"] = "ignored";
  const Config cfg = settings_from_values(values);
  CHECK(cfg.mumu_dir == "D:/MuMu 10");
  CHECK(cfg.instance == 3);
  CHECK(cfg.adb_port == 1);
  CHECK(cfg.server_tabs == std::vector<std::string>{"A", "B", "C", "D"});
  CHECK(cfg.quest_click_point == std::array<int, 2>{10, 20});
  CHECK(cfg.dialogue_skip_point == std::array<int, 2>{-5, -6});
  CHECK(cfg.match_threshold == doctest::Approx(0.9));
  CHECK(cfg.delay_min == doctest::Approx(1.0));
  CHECK(cfg.delay_max == doctest::Approx(1.5));
  CHECK(cfg.screenshots_max_files == 0);
  CHECK(cfg.match_threads == 0);

  // Additional Config fields (optional keys, dirs) round-trip through base.
  Config base;
  base.ocr_backend = "winrt";
  base.adb_transport = "socket";
  base.foreground_cache_ms = 250;
  base.match_threads = 4;
  base.templates_dir = "my_tpl";
  auto with_base = values_from_config(base);
  with_base["instance"] = "9";
  const Config merged = settings_from_values(with_base, base);
  CHECK(merged.ocr_backend == "winrt");
  CHECK(merged.adb_transport == "socket");
  CHECK(merged.foreground_cache_ms == 250);
  CHECK(merged.match_threads == 4);
  CHECK(merged.templates_dir == "my_tpl");
  CHECK(merged.instance == 9);

  // A missing key is treated like Python values.get(key, "") -> error.
  auto missing_key = defaults;
  missing_key.erase("mumu_dir");
  CHECK(expect_settings_error(missing_key) == "โฟลเดอร์ MuMu: ห้ามเว้นว่าง");
}

TEST_CASE("GUI settings: validation errors use exact Thai messages") {
  const auto d = values_from_config(Config());
  // sanity: defaults are valid
  CHECK(expect_settings_error(d).empty());

  CHECK(single_error(d, "mumu_dir", "") == "โฟลเดอร์ MuMu: ห้ามเว้นว่าง");
  CHECK(single_error(d, "instance", "abc") == "MuMu instance: ต้องเป็นจำนวนเต็ม");
  CHECK(single_error(d, "instance", "-1") == "MuMu instance: ต้องเป็น 0 หรือมากกว่า");
  CHECK(single_error(d, "adb_port", "abc") ==
        "ADB port (เว้นว่าง = อัตโนมัติ): ต้องเป็นจำนวนเต็ม หรือเว้นว่าง");
  CHECK(single_error(d, "adb_port", "0") ==
        "ADB port (เว้นว่าง = อัตโนมัติ): ต้องอยู่ระหว่าง 1-65535 (หรือเว้นว่าง)");
  CHECK(single_error(d, "adb_port", "65536") ==
        "ADB port (เว้นว่าง = อัตโนมัติ): ต้องอยู่ระหว่าง 1-65535 (หรือเว้นว่าง)");
  CHECK(single_error(d, "package", "") == "Package เกม: ห้ามเว้นว่าง");
  CHECK(single_error(d, "server_tabs", " , , ") ==
        "แท็บเซิร์ฟเวอร์ (คั่นด้วย ,): ต้องมีอย่างน้อย 1 ค่า");
  CHECK(single_error(d, "match_threshold", "abc") == "match_threshold (0-1]: ต้องเป็นตัวเลข");
  CHECK(single_error(d, "match_threshold", "0") ==
        "match_threshold (0-1]: ต้องมากกว่า 0 และไม่เกิน 1");
  CHECK(single_error(d, "match_threshold", "1.01") ==
        "match_threshold (0-1]: ต้องมากกว่า 0 และไม่เกิน 1");
  CHECK(single_error(d, "sleep_scale", "0.04") == "sleep_scale (0.05-10): ต้องอยู่ระหว่าง 0.05-10");
  CHECK(single_error(d, "sleep_scale", "10.1") == "sleep_scale (0.05-10): ต้องอยู่ระหว่าง 0.05-10");
  CHECK(single_error(d, "delay_min", "-0.1") == "delay_min (วินาที): ต้องไม่ติดลบ");
  CHECK(single_error(d, "delay_max", "-1") == "delay_max (วินาที): ต้องไม่ติดลบ");
  CHECK(single_error(d, "check_interval", "0") == "check_interval (วินาที): ต้องมากกว่า 0");
  CHECK(single_error(d, "stuck_timeout", "-1") ==
        "stuck_timeout (วินาที, 0=ปิด): ต้องไม่ติดลบ (0 = ปิด)");
  CHECK(single_error(d, "quest_click_interval", "0") ==
        "quest_click_interval (วินาที): ต้องมากกว่า 0");
  CHECK(single_error(d, "quest_click_point", "1,2,3") ==
        "จุดคลิกแผงเควส (x, y): ต้องเป็น x, y (เช่น 230, 285)");
  CHECK(single_error(d, "quest_click_point", "a,b") ==
        "จุดคลิกแผงเควส (x, y): x และ y ต้องเป็นจำนวนเต็ม");
  CHECK(single_error(d, "dialogue_skip_point", "1") ==
        "จุดข้ามบทสนทนา (x, y): ต้องเป็น x, y (เช่น 230, 285)");
  CHECK(single_error(d, "screenshots_max_files", "-1") ==
        "เก็บภาพหน้าจอสูงสุด (ไฟล์): ต้องไม่ติดลบ");
  CHECK(single_error(d, "screenshots_max_age_days", "-1") ==
        "ลบภาพเก่ากว่า (วัน, 0=ไม่จำกัด): ต้องไม่ติดลบ");
  CHECK(single_error(d, "templates_dir", "") == "โฟลเดอร์ templates: ห้ามเว้นว่าง");
  CHECK(single_error(d, "screenshots_dir", "") == "โฟลเดอร์ screenshots: ห้ามเว้นว่าง");
  CHECK(single_error(d, "logs_dir", "") == "โฟลเดอร์ logs: ห้ามเว้นว่าง");
  CHECK(single_error(d, "adb_transport", "bogus") ==
        "adb_transport (auto/socket/process): ต้องเป็น auto, socket หรือ process");
  CHECK(single_error(d, "foreground_cache_ms", "-1") ==
        "foreground_cache_ms (มิลลิวินาที, 0=ปิด): ต้องไม่ติดลบ");
  CHECK(single_error(d, "match_threads", "-1") ==
        "match_threads (0=อัตโนมัติ, 1=ปิดขนาน): ต้องไม่ติดลบ");
  CHECK(single_error(d, "ocr_backend", "bogus") ==
        "ocr_backend (auto/winrt/powershell): ต้องเป็น auto, winrt หรือ powershell");

  auto bad_delay = d;
  bad_delay["delay_min"] = "2";
  bad_delay["delay_max"] = "1";
  CHECK(expect_settings_error(bad_delay) == "delay_max ต้องมากกว่าหรือเท่ากับ delay_min");

  auto ok = d;
  ok["adb_port"] = "";
  ok["server_tabs"] = "Prontera";
  ok["quest_click_point"] = "230,285";
  ok["delays_dummy"] = "x";
  CHECK(expect_settings_error(ok).empty());
  const Config cfg = settings_from_values(ok);
  CHECK_FALSE(cfg.adb_port.has_value());
  CHECK(cfg.quest_click_point == std::array<int, 2>{230, 285});
}

TEST_CASE("GUI settings: save preserves optional keys and unknown keys") {
  testutil::TempDir tmp;
  RootGuard guard(tmp.path);
  const fs::path cfg_path = tmp.path / "config.json";
  write_text_file(cfg_path, R"({
  "mumu_dir": "C:\\Custom",
  "instance": 4,
  "adb_port": 7555,
  "package": "com.example.game",
  "server_name": "ServerX",
  "server_tabs": ["A", "B"],
  "templates_dir": "tpl",
  "screenshots_dir": "shots",
  "logs_dir": "lg",
  "match_threshold": 0.91,
  "delay_min": 0.1,
  "delay_max": 0.2,
  "sleep_scale": 0.5,
  "check_interval": 0.4,
  "stuck_timeout": 30.0,
  "quest_click_point": [100, 200],
  "quest_click_interval": 3.5,
  "dialogue_skip_point": [300, 400],
  "screenshots_max_files": 50,
  "screenshots_max_age_days": 3,
  "adb_transport": "socket",
  "foreground_cache_ms": 123,
  "match_threads": 4,
  "ocr_backend": "winrt",
  "unknown_future_key": {"keep": [1, 2, 3]}
})");

  const Config base = Config::load();
  CHECK(base.adb_transport == "socket");
  CHECK(base.foreground_cache_ms == 123);
  CHECK(base.match_threads == 4);
  CHECK(base.ocr_backend == "winrt");
  auto values = values_from_config(base);
  CHECK(values.at("adb_transport") == "socket");
  CHECK(values.at("foreground_cache_ms") == "123");
  CHECK(values.at("match_threads") == "4");
  CHECK(values.at("ocr_backend") == "winrt");
  values["instance"] = "7";
  values["adb_port"] = "";
  values["match_threads"] = "0";
  const Config edited = settings_from_values(values, base);
  const fs::path saved = edited.save();
  CHECK(saved == cfg_path);
  const auto parsed = try_parse_json(read_all(cfg_path));
  REQUIRE(parsed.has_value());
  CHECK((*parsed)["instance"] == 7);
  CHECK((*parsed)["adb_port"].is_null());
  CHECK((*parsed)["match_threads"] == 0);
  CHECK((*parsed)["adb_transport"] == "socket");
  CHECK((*parsed)["foreground_cache_ms"] == 123);
  CHECK((*parsed)["ocr_backend"] == "winrt");
  CHECK((*parsed)["unknown_future_key"] == Json::parse(R"({"keep":[1,2,3]})"));
}

// ===========================================================================
// Pure helpers: accounts, logs, state text, assets, tools, harvest
// ===========================================================================

TEST_CASE("GUI accounts helpers: validation, table status, combo, header") {
  {
    const auto r = validate_account_edit(std::nullopt, "  ", "pw", "n");
    CHECK_FALSE(r.ok);
    CHECK(r.error == "กรุณากรอก ID / อีเมล");
  }
  {
    const auto r = validate_account_edit(std::nullopt, "id", "   ", "n");
    CHECK_FALSE(r.ok);
    CHECK(r.error == "กรุณากรอกรหัสผ่าน");
  }
  {
    const auto r = validate_account_edit(std::nullopt, "a,b", "pw", "n");
    CHECK_FALSE(r.ok);
    CHECK(r.error == "ID และรหัสผ่านต้องไม่มีเครื่องหมาย ,");
  }
  {
    const auto r = validate_account_edit(std::nullopt, "id", "p,w", "n");
    CHECK_FALSE(r.ok);
    CHECK(r.error == "ID และรหัสผ่านต้องไม่มีเครื่องหมาย ,");
  }
  {
    const auto r = validate_account_edit(std::nullopt, "  user3 ", " pass3 ", " ใหม่ ");
    CHECK(r.ok);
    CHECK(r.error.empty());
    CHECK(r.account.name == "user3");
    CHECK(r.account.id == "user3");
    CHECK(r.account.password == "pass3");
    CHECK(r.account.note == "ใหม่");
  }
  {
    const Account existing{"keep_name", "same", "old", "oldnote"};
    const auto r = validate_account_edit(existing, "same", "newpass", "");
    CHECK(r.ok);
    CHECK(r.account.name == "keep_name");
    CHECK(r.account.password == "newpass");
  }
  {
    const Account existing{"keep_name", "old_id", "old", "oldnote"};
    const auto r = validate_account_edit(existing, "new_id", "pw", "");
    CHECK(r.ok);
    CHECK(r.account.name == "new_id");
  }

  CHECK(account_status_text(true) == "เสร็จแล้ว");
  CHECK(account_status_text(false) == "ยังไม่เสร็จ");
  const std::vector<Account> accounts = {
      {"user1", "user1", "pass1", "หลัก"},
      {"user2", "user2", "pass2", "สำรอง"},
  };
  const auto labels = switch_combo_labels(accounts);
  REQUIRE(labels.size() == 2);
  CHECK(labels[0] == "1. user1");
  CHECK(labels[1] == "2. user2");
  CHECK(default_switch_index(accounts, {}) == 0);
  CHECK(default_switch_index(accounts, {"user1"}) == 1);
  CHECK(default_switch_index(accounts, {"user1", "user2"}) == 0);
  CHECK(default_switch_index({}, {}) == -1);

  CHECK(mask_secret("pass1") == "p***1");
  CHECK(accounts_dirty_text(true).find("ยังไม่บันทึก") != std::string::npos);
  CHECK(accounts_dirty_text(false).empty());
}

TEST_CASE("GUI accounts header text relative to root") {
  testutil::TempDir tmp;
  RootGuard guard(tmp.path);
  CHECK(accounts_header_text(tmp.path / "accounts.txt", false, 0) ==
        "ไฟล์บัญชี: accounts.txt (ยังไม่มีไฟล์ — กด 'บันทึก' เพื่อสร้าง) • 0 บัญชี");
  write_text_file(tmp.path / "accounts.txt", "u,p\n");
  CHECK(accounts_header_text(tmp.path / "accounts.txt", true, 2) ==
        "ไฟล์บัญชี: accounts.txt (มีไฟล์แล้ว) • 2 บัญชี");
  const fs::path outside = tmp.path.parent_path() / "elsewhere_accounts.txt";
  const std::string expected = "ไฟล์บัญชี: " + path_to_utf8(outside) + " (มีไฟล์แล้ว) • 1 บัญชี";
  CHECK(accounts_header_text(outside, true, 1) == expected);
}

TEST_CASE("GUI log helpers: tags, colours, formatting") {
  CHECK(log_tag_for_level(LogLevel::Debug) == LogTag::Info);
  CHECK(log_tag_for_level(LogLevel::Info) == LogTag::Info);
  CHECK(log_tag_for_level(LogLevel::Warning) == LogTag::Warning);
  CHECK(log_tag_for_level(LogLevel::Error) == LogTag::Error);
  CHECK(std::string(log_tag_hex(LogTag::Info)) == "#cfd3d8");
  CHECK(std::string(log_tag_hex(LogTag::Warning)) == "#e5c07b");
  CHECK(std::string(log_tag_hex(LogTag::Error)) == "#f47067");

  const auto info = format_gui_log_line(
      LogLevel::Info, "2026-12-29 10:11:12 INFO bot.automation hello world");
  CHECK(info.tag == LogTag::Info);
  CHECK(info.text == "10:11:12  INFO     hello world");
  const auto warn = format_gui_log_line(
      LogLevel::Warning, "2026-12-29 10:11:12 WARNING bot.gui careful");
  CHECK(warn.tag == LogTag::Warning);
  CHECK(warn.text == "10:11:12  WARNING  careful");
  const auto err =
      format_gui_log_line(LogLevel::Error, "2026-12-29 10:11:12 ERROR bot.gui boom");
  CHECK(err.tag == LogTag::Error);
  CHECK(err.text == "10:11:12  ERROR    boom");
  const auto raw = format_gui_log_line(LogLevel::Info, "not a logger line");
  CHECK(raw.text == "not a logger line");

  const auto hw = format_log_message_line("2026-12-29 10:11:12 WARNING bot.harvest x");
  CHECK(hw.tag == LogTag::Warning);
  CHECK(hw.text == "2026-12-29 10:11:12 WARNING bot.harvest x");
  const auto he = format_log_message_line("2026-12-29 10:11:12 ERROR bot.harvest y");
  CHECK(he.tag == LogTag::Error);
}

TEST_CASE("GUI state / status text helpers") {
  CHECK(screen_label("") == "—");
  CHECK(screen_label("in_game") == "อยู่ในเกม");
  CHECK(screen_label("switching") == "กำลังสลับบัญชี");
  CHECK(screen_label("class2_done") == "เปลี่ยน Class 2 (Bard) เสร็จแล้ว");
  CHECK(screen_label("all_done") == "ทำครบทุกบัญชีแล้ว");
  CHECK(screen_label("login") == "หน้า login");
  CHECK(screen_label("login_submitted") == "ส่งข้อมูล login แล้ว (รอเข้าเกม)");
  CHECK(screen_label("class2_confirm") == "ยืนยันการเปลี่ยน Class 2");
  CHECK(screen_label("title") == "หน้า title");
  CHECK(screen_label("char_select") == "หน้าเลือกตัวละคร");
  CHECK(screen_label("custom_screen") == "custom_screen");

  CHECK(current_account_text(0, "user1") == "#1  user1");
  CHECK(current_account_text(-1, "user1") == "— (ยังไม่เริ่ม / จะเริ่มบัญชีแรก)");
  CHECK(current_account_text(0, "") == "— (ยังไม่เริ่ม / จะเริ่มบัญชีแรก)");
  CHECK(progress_text(2, 5) == "ทำเสร็จแล้ว 2/5 บัญชี");
  CHECK(progress_text(0, 0) == "— (ยังไม่มีบัญชี)");
  CHECK(format_elapsed(0) == "00:00:00");
  CHECK(format_elapsed(-5) == "00:00:00");
  CHECK(format_elapsed(3661.9) == "01:01:01");
  CHECK(format_elapsed(360000.0 + 59) == "100:00:59");

  CHECK(parse_run_cycles("3") == std::optional<int>(3));
  CHECK(parse_run_cycles(" 12 ") == std::optional<int>(12));
  CHECK_FALSE(parse_run_cycles("0").has_value());
  CHECK_FALSE(parse_run_cycles("-1").has_value());
  CHECK_FALSE(parse_run_cycles("abc").has_value());
  CHECK_FALSE(parse_run_cycles("").has_value());

  CHECK(all_accounts_are_examples({}));
  CHECK(all_accounts_are_examples(
      {Account{"your_id", "your_id", "p", ""}, Account{"x", "YOUR_EMAIL", "p", ""}}));
  CHECK_FALSE(all_accounts_are_examples(
      {Account{"your_id", "your_id", "p", ""}, Account{"x", "user1", "p", ""}}));

  const auto idle = bot_status_badge(false, false);
  CHECK(idle.label == "● หยุดอยู่");
  CHECK(idle.bg_hex == "#35383d");
  CHECK(idle.fg_hex == "#c9ced6");
  const auto running = bot_status_badge(true, false);
  CHECK(running.label == "● กำลังทำงาน");
  CHECK(running.bg_hex == "#1f4229");
  const auto stopping = bot_status_badge(false, true);
  CHECK(stopping.label == "● กำลังหยุด...");
  CHECK(stopping.bg_hex == "#4a3a18");

  CHECK(harvest_state_badge("harvesting").label == "● เก็บเกี่ยว");
  CHECK(harvest_state_badge("navigating").label == "● กำลังนำทาง");
  CHECK(harvest_state_badge("selecting").label == "● เลือกไอเทม");
  CHECK(harvest_state_badge("stopping").label == "● กำลังหยุด...");
  CHECK(harvest_state_badge("error").label == "● ผิดพลาด");
  CHECK(harvest_state_badge("stopped").label == "● หยุดแล้ว");
  CHECK(harvest_state_badge("weird").label == "● หยุดแล้ว");
}

TEST_CASE("GUI asset, icon, log file and tool helpers") {
  testutil::TempDir tmp;
  RootGuard guard(tmp.path);
  write_text_file(tmp.path / "assets" / "icon_hz.ico", "ico");
  CHECK(asset_path("icon_hz.ico") == tmp.path / "assets" / "icon_hz.ico");
  CHECK(asset_path("missing.png").empty());

  const auto candidates = harvest_icon_candidates("collect/herb_01.png", tmp.path);
  REQUIRE(candidates.size() >= 2);
  CHECK(candidates[0] == tmp.path / "assets" / "harvest" / "icons" / "collect" / "herb_01.png");
  CHECK(candidates[1] == tmp.path / "modes" / "harvest" / "icons" / "collect" / "herb_01.png");
  // Reference project fallback path is present (SPEC task Phase 5).
  bool has_ref = false;
  for (const auto& c : candidates) {
    if (c == fs::path(LR"(D:\project\hail-hydra\assets\harvest\icons)") /
                     fs::path("collect/herb_01.png")) {
      has_ref = true;
    }
  }
  CHECK(has_ref);
  write_text_file(candidates[0], "png");
  CHECK(harvest_icon_path("collect/herb_01.png", tmp.path) == candidates[0]);

  // latest harvest log + tail_lines
  write_text_file(tmp.path / "logs" / "harvest_20261228.log", "old\n");
  write_text_file(tmp.path / "logs" / "harvest_20261229.log", "a\nb\nc\n");
  fs::last_write_time(tmp.path / "logs" / "harvest_20261228.log",
                      fs::last_write_time(tmp.path / "logs" / "harvest_20261229.log") -
                          std::chrono::hours(24));
  const auto latest = latest_harvest_log(tmp.path / "logs");
  REQUIRE(latest.has_value());
  CHECK(latest->filename() == "harvest_20261229.log");
  CHECK_FALSE(latest_harvest_log(tmp.path / "no_logs").has_value());
  const auto tail = tail_lines("l1\nl2\nl3\nl4\n", 2);
  CHECK(tail == std::vector<std::string>{"l3", "l4"});
  CHECK(tail_lines("only", 5) == std::vector<std::string>{"only"});

  // info label formatting
  CHECK(format_info_label("adb.exe", "C:/adb.exe") == "adb.exe      : C:/adb.exe");
  CHECK(format_info_label("MuMuManager", "x") == "MuMuManager  : x");
  CHECK(format_info_label_error("adb.exe", "not found") ==
        "adb.exe      : ไม่พบ (not found)");

  // clean screenshots keeps .gitkeep
  const fs::path folder = tmp.path / "screenshots";
  write_text_file(folder / ".gitkeep", "");
  write_text_file(folder / "a.png", "a");
  write_text_file(folder / "b.png", "b");
  const auto cleaned = clean_all_screenshots(folder);
  CHECK(cleaned.removed == 2);
  CHECK(cleaned.left == 0);
  CHECK(fs::exists(folder / ".gitkeep"));
  CHECK_FALSE(fs::exists(folder / "a.png"));
}

TEST_CASE("GUI Python float formatting") {
  CHECK(py_float_str(0.82) == "0.82");
  CHECK(py_float_str(0.4) == "0.4");
  CHECK(py_float_str(0.6) == "0.6");
  CHECK(py_float_str(60.0) == "60.0");
  CHECK(py_float_str(3.0) == "3.0");
  CHECK(py_float_str(1.5) == "1.5");
  CHECK(py_float_str(0.0) == "0.0");
  CHECK(parse_py_int64("1_000") == std::optional<long long>(1000));
  CHECK_FALSE(parse_py_int64("1__0").has_value());
  CHECK_FALSE(parse_py_int64("_1").has_value());
  CHECK(parse_py_float("1_0.5") == std::optional<double>(10.5));
  CHECK_FALSE(parse_py_float("abc").has_value());
  CHECK_FALSE(parse_py_float("").has_value());
}

TEST_CASE("Harvest form helpers mirror modes/harvest/ui.py validation") {
  HarvestConfig cfg;
  const HarvestUiFields defaults = harvest_ui_fields_from_config(cfg);
  CHECK(defaults.instance == "1");
  CHECK(defaults.adb_port == "");
  CHECK(defaults.run_mode == "continuous");
  CHECK(defaults.cycles == "1");
  CHECK(defaults.detect_interval == "0.8");
  CHECK(defaults.start_cooldown == "3.0");
  CHECK(defaults.item_tap_delay == "1.2");
  CHECK(defaults.nav_delay == "2.5");
  CHECK(defaults.confirm_delay == "1.5");

  {
    HarvestUiFields f = defaults;
    f.instance = "abc";
    CHECK(apply_harvest_ui_fields(cfg, f) ==
          std::optional<std::string>("MuMu instance ต้องเป็นตัวเลขตั้งแต่ 0 ขึ้นไป"));
    f.instance = "-1";
    CHECK(apply_harvest_ui_fields(cfg, f) ==
          std::optional<std::string>("MuMu instance ต้องเป็นตัวเลขตั้งแต่ 0 ขึ้นไป"));
    f.instance = "2";
    f.adb_port = "70000";
    CHECK(apply_harvest_ui_fields(cfg, f) ==
          std::optional<std::string>("ADB port ต้องเป็น 1-65535 หรือเว้นว่าง"));
    f.adb_port = "abc";
    CHECK(apply_harvest_ui_fields(cfg, f) ==
          std::optional<std::string>("ADB port ต้องเป็น 1-65535 หรือเว้นว่าง"));
    f.adb_port = "7555";
    f.run_mode = "cycles";
    f.cycles = "0";
    CHECK(apply_harvest_ui_fields(cfg, f) ==
          std::optional<std::string>("จำนวนรอบต้องเป็นตัวเลขตั้งแต่ 1 ขึ้นไป"));
    f.cycles = "5";
    f.detect_interval = "-1";
    CHECK(apply_harvest_ui_fields(cfg, f) ==
          std::optional<std::string>("detect_interval ต้องเป็นตัวเลขตั้งแต่ 0 ขึ้นไป"));
    f.detect_interval = "0.5";
    f.confirm_delay = "abc";
    CHECK(apply_harvest_ui_fields(cfg, f) ==
          std::optional<std::string>("confirm_delay ต้องเป็นตัวเลขตั้งแต่ 0 ขึ้นไป"));
    f.confirm_delay = "1.5";
    CHECK_FALSE(apply_harvest_ui_fields(cfg, f).has_value());
    CHECK(cfg.instance == 2);
    CHECK(cfg.adb_port == std::optional<int>(7555));
    CHECK_FALSE(cfg.continuous);
    CHECK(cfg.max_cycles == 5);
    CHECK(cfg.detect_interval == doctest::Approx(0.5));
  }
  {
    // continuous mode ignores an invalid cycles text and forces max_cycles=1
    HarvestUiFields f = defaults;
    f.run_mode = "continuous";
    f.cycles = "abc";
    CHECK_FALSE(apply_harvest_ui_fields(cfg, f).has_value());
    CHECK(cfg.continuous);
    CHECK(cfg.max_cycles == 1);
    CHECK_FALSE(cfg.adb_port.has_value());
  }
}

TEST_CASE("Harvest status view mirrors ui.py cycles/error message logic") {
  {
    const Json status = Json::parse(
        R"({"state":"harvesting","message":"เก็บเกี่ยวอยู่","cycles":3,"error":null})");
    const auto view = harvest_status_view(status);
    CHECK(view.state == "harvesting");
    CHECK(view.message == "เก็บเกี่ยวอยู่  (กดเริ่มแล้ว 3 ครั้ง)");
  }
  {
    const Json status =
        Json::parse(R"({"state":"stopped","message":"กดแล้ว 2 ครั้ง","cycles":2})");
    const auto view = harvest_status_view(status);
    CHECK(view.message == "กดแล้ว 2 ครั้ง");
  }
  {
    const Json status = Json::parse(
        R"({"state":"error","message":"old","cycles":1,"error":"device offline"})");
    const auto view = harvest_status_view(status);
    CHECK(view.state == "error");
    CHECK(view.message == "device offline");
  }
  {
    const Json status = Json::parse(R"({"state":"running","message":"ok","cycles":4})");
    const auto view = harvest_status_view(status);
    CHECK(view.message == "ok");  // cycles suffix only for harvesting/stopped/error
  }
  {
    const Json status = Json::parse(R"({})");
    const auto view = harvest_status_view(status);
    CHECK(view.state == "stopped");
    CHECK(view.message == "");
  }
}

TEST_CASE("HarvestController: select item saves config, validation and status poll") {
  testutil::TempDir tmp;
  RootGuard guard(tmp.path);
  Logger logger;
  {
    HarvestController harvest(logger);
    CHECK(harvest.fields().instance == "1");
    CHECK(harvest.fields().run_mode == "continuous");
    CHECK(harvest.selected_text() == "ยังไม่ได้เลือกไอเทม (เลือกได้ครั้งละ 1 ไอเทม)");
    CHECK(harvest.start_enabled());
    CHECK_FALSE(harvest.stop_enabled());

    harvest.select_item("collect/herb_01");
    CHECK(harvest.selected_item() == std::optional<std::string>("collect/herb_01"));
    CHECK(harvest.selected_text() ==
          "ไอเทมที่เลือก: " + std::string(get_item("collect/herb_01")->label) +
              "  (collect/herb_01)");
    const HarvestConfig saved = load_config(harvest.paths().config());
    CHECK(saved.selected_item == std::optional<std::string>("collect/herb_01"));

    // first poll with no worker and no status.json
    harvest.poll_once();
    CHECK(harvest.status_state() == "stopped");
    CHECK(harvest.status_message() == "พร้อมทำงาน — เลือกไอเทมแล้วกดเริ่ม Harvest");

    FakeDialogs dialogs;
    // invalid instance -> error dialog, worker not started
    harvest.fields().instance = "abc";
    harvest.on_start(dialogs);
    REQUIRE(dialogs.errors.size() == 1);
    CHECK(dialogs.errors[0].title == "Harvest");
    CHECK(dialogs.errors[0].message == "MuMu instance ต้องเป็นตัวเลขตั้งแต่ 0 ขึ้นไป");
    harvest.fields().instance = "1";

    // missing templates -> warning with the exact template hint
    harvest.on_start(dialogs);
    REQUIRE(dialogs.warnings.size() == 1);
    CHECK(dialogs.warnings[0].title == "Harvest — ยังขาด template");
    CHECK(dialogs.warnings[0].message.find("  • items/collect/herb_01") !=
          std::string::npos);
    CHECK(dialogs.warnings[0].message.find("  • nav/start_collect") !=
          std::string::npos);
    CHECK(dialogs.warnings[0].message.find(
              "python -m modes.harvest.pick items/collect/herb_01 --instance 1") !=
          std::string::npos);
    CHECK(dialogs.warnings[0].message.find("หมวดที่เลือก: collect") != std::string::npos);

    // stop without worker
    harvest.on_stop();
    CHECK(harvest.status_state() == "stopped");
    CHECK(harvest.status_message() == "ไม่มี harvest worker กำลังทำงาน");

    // explicit save fields validates + writes harvest config.json
    harvest.fields().run_mode = "cycles";
    harvest.fields().cycles = "4";
    harvest.fields().detect_interval = "0.4";
    CHECK(harvest.save_fields(dialogs));
    const HarvestConfig saved2 = load_config(harvest.paths().config());
    CHECK_FALSE(saved2.continuous);
    CHECK(saved2.max_cycles == 4);
    CHECK(saved2.detect_interval == doctest::Approx(0.4));
    CHECK(saved2.selected_item == std::optional<std::string>("collect/herb_01"));
  }
}

// ===========================================================================
// Ported tests/test_gui_flow.py flows (with fake bot/device/tool backends)
// ===========================================================================

TEST_CASE("GUI flow: start and stop continuous") {
  FlowFixture f;
  CHECK(f.core->status() == GuiStatus::Idle);
  CHECK(f.core->start_enabled());
  CHECK_FALSE(f.core->stop_enabled());
  CHECK(f.core->settings_save_enabled());

  f.core->on_start(f.dialogs);
  REQUIRE(f.wait_until([&] {
    return f.bot->bots_created_count() > 0 && !f.bot->run_calls_snapshot().empty();
  }));
  CHECK(f.core->status() == GuiStatus::Running);
  const auto runs = f.bot->run_calls_snapshot();
  REQUIRE(runs.size() == 1);
  CHECK(runs[0].task == "quest");
  CHECK_FALSE(runs[0].max_cycles.has_value());
  CHECK(f.bot->switch_calls_snapshot().empty());
  CHECK_FALSE(f.core->start_enabled());
  CHECK(f.core->stop_enabled());
  CHECK_FALSE(f.core->settings_save_enabled());

  f.core->on_stop();
  CHECK(f.core->status() == GuiStatus::Stopping);
  REQUIRE(f.wait_until([&] { return f.core->status() == GuiStatus::Idle; }));
  CHECK(f.bot->stop_calls_snapshot() == 1);
  CHECK_FALSE(f.core->worker_alive());
  CHECK(f.core->start_enabled());
  CHECK_FALSE(f.core->stop_enabled());
  CHECK(f.core->settings_save_enabled());
  CHECK(f.dialogs.errors.empty());
  CHECK(f.dialogs.warnings.empty());
}

TEST_CASE("GUI flow: cycles mode passes max cycles") {
  FlowFixture f;
  f.core->set_run_mode("cycles");
  f.core->set_cycles_text("3");
  f.core->on_start(f.dialogs);
  REQUIRE(f.wait_until([&] {
    return f.bot->bots_created_count() > 0 && !f.bot->run_calls_snapshot().empty();
  }));
  const auto runs = f.bot->run_calls_snapshot();
  REQUIRE(runs.size() == 1);
  CHECK(runs[0].task == "quest");
  CHECK(runs[0].max_cycles == std::optional<int>(3));
  REQUIRE(f.wait_until([&] { return f.core->status() == GuiStatus::Idle; }));
}

TEST_CASE("GUI flow: invalid cycles shows error and does not start") {
  {
    FlowFixture f;
    f.core->set_run_mode("cycles");
    f.core->set_cycles_text("0");
    f.core->on_start(f.dialogs);
    CHECK(f.bot->bots_created_count() == 0);
    CHECK(f.core->status() == GuiStatus::Idle);
    REQUIRE(f.dialogs.errors.size() == 1);
    CHECK(f.dialogs.errors[0].title == "จำนวนรอบไม่ถูกต้อง");
    CHECK(f.dialogs.errors[0].message ==
          "กรุณาใส่จำนวนรอบเป็นจำนวนเต็มตั้งแต่ 1 ขึ้นไป");
  }
  {
    FlowFixture f;
    f.core->set_run_mode("cycles");
    f.core->set_cycles_text("abc");
    f.core->on_start(f.dialogs);
    CHECK(f.bot->bots_created_count() == 0);
    CHECK(f.core->status() == GuiStatus::Idle);
    CHECK(f.dialogs.errors.size() == 1);
    CHECK(f.dialogs.errors[0].title == "จำนวนรอบไม่ถูกต้อง");
  }
}

TEST_CASE("GUI flow: switch account starts switch then quest") {
  FlowFixture f;
  f.core->set_switch_index(1);
  f.core->on_tool_switch_account(f.dialogs);
  REQUIRE(f.wait_until([&] {
    return f.bot->bots_created_count() > 0 && !f.bot->run_calls_snapshot().empty();
  }));
  const auto switches = f.bot->switch_calls_snapshot();
  REQUIRE(switches.size() == 1);
  CHECK(switches[0] == 1);
  const auto runs = f.bot->run_calls_snapshot();
  REQUIRE(runs.size() == 1);
  CHECK(runs[0].task == "quest");
  CHECK_FALSE(runs[0].max_cycles.has_value());
  CHECK(f.core->status() == GuiStatus::Running);
  f.core->on_stop();
  REQUIRE(f.wait_until([&] { return f.core->status() == GuiStatus::Idle; }));
  CHECK(f.dialogs.errors.empty());
}

TEST_CASE("GUI flow: accounts edit save roundtrip") {
  FlowFixture f;
  f.core->add_account(Account{"user3", "user3", "pass3", "ใหม่"});
  CHECK(f.core->accounts_dirty());
  CHECK(f.core->accounts_header_text().find("3 บัญชี") != std::string::npos);
  CHECK(f.core->accounts_dirty_text().find("ยังไม่บันทึก") != std::string::npos);
  CHECK(f.core->on_account_save(f.dialogs));
  CHECK_FALSE(f.core->accounts_dirty());
  CHECK(f.core->accounts_dirty_text().empty());
  const std::string content = read_all(f.core->accounts_path());
  const auto lines = split_log_lines(content);
  REQUIRE_FALSE(lines.empty());
  CHECK(lines.back() == "user3,pass3,ใหม่");
  const auto loaded = load_accounts(f.core->accounts_path());
  REQUIRE(loaded.size() == 3);
  CHECK(loaded[0].id == "user1");
  CHECK(loaded[1].id == "user2");
  CHECK(loaded[2].id == "user3");
  CHECK(loaded[2].name == "user3");
  CHECK(loaded[2].note == "ใหม่");
  CHECK(f.dialogs.errors.empty());
}

TEST_CASE("GUI flow: cannot save empty accounts") {
  FlowFixture f;
  f.core->delete_account(0);
  f.core->delete_account(0);
  REQUIRE(f.core->accounts().empty());
  CHECK(f.core->accounts_dirty());
  CHECK_FALSE(f.core->save_accounts_disk(f.dialogs));
  REQUIRE(f.dialogs.errors.size() == 1);
  CHECK(f.dialogs.errors[0].title == "บันทึกรายชื่อบัญชีไม่สำเร็จ");
  CHECK(f.dialogs.errors[0].message == "ต้องมีบัญชีอย่างน้อย 1 บัญชี");
}

TEST_CASE("GUI flow: Harvest accounts and state are isolated from Quest") {
  FlowFixture f;
  const fs::path quest_state = f.tmp.path / "state.json";
  const fs::path harvest_dir = f.tmp.path / "modes" / "harvest";
  write_text_file(quest_state,
                  R"({"current_index":0,"current_id":"user1","done_ids":["user1"]})");
  f.core->refresh_state_ui();
  CHECK(f.core->done_ids().count("user1") == 1);
  REQUIRE(f.core->accounts().size() == 2);

  f.core->set_mode(GuiMode::Harvest, f.dialogs);
  CHECK(f.core->harvest_mode());
  CHECK(f.core->accounts().empty());
  CHECK(f.core->accounts_path() == harvest_dir / "accounts.txt");
  CHECK(f.core->done_ids().empty());
  CHECK(fs::exists(quest_state));

  f.core->add_account(Account{"harv", "harv", "passh", "harvest only"});
  CHECK(f.core->on_account_save(f.dialogs));
  CHECK(fs::exists(harvest_dir / "accounts.txt"));
  CHECK_FALSE(fs::exists(harvest_dir / "state.json"));
  CHECK(read_all(f.tmp.path / "accounts.txt").find("harv") == std::string::npos);

  write_text_file(harvest_dir / "state.json",
                  R"({"current_index":0,"current_id":"harv","done_ids":["harv"],"last_screen":"harvesting"})");
  f.core->refresh_state_ui();
  CHECK(f.core->done_ids().count("harv") == 1);
  CHECK(f.core->state_current().find("harv") != std::string::npos);
  CHECK(f.core->state_current().find("user1") == std::string::npos);

  f.core->set_mode(GuiMode::Quest, f.dialogs);
  CHECK_FALSE(f.core->harvest_mode());
  CHECK(f.core->accounts().size() == 2);
  CHECK(f.core->done_ids().count("user1") == 1);
  CHECK(f.core->done_ids().count("harv") == 0);
  CHECK(read_all(harvest_dir / "accounts.txt").find("harv") != std::string::npos);

  // Reset state in Harvest mode only removes Harvest state, never Quest state.
  f.core->set_mode(GuiMode::Harvest, f.dialogs);
  f.core->on_tool_reset_state(f.dialogs);
  REQUIRE(f.wait_until([&] { return !f.core->tool_busy(); }));
  CHECK_FALSE(fs::exists(harvest_dir / "state.json"));
  CHECK(fs::exists(quest_state));

  // Switching accounts is a Quest-only tool; Harvest accounts must not start Quest.
  f.core->set_switch_index(0);
  const size_t before = f.bot->run_calls_snapshot().size();
  f.core->on_tool_switch_account(f.dialogs);
  CHECK(f.bot->run_calls_snapshot().size() == before);
  REQUIRE_FALSE(f.dialogs.infos.empty());
  CHECK(f.dialogs.infos.back().title == "โหมด Harvest");
}

TEST_CASE("GUI flow: tool reset state worker updates UI") {
  FlowFixture f;
  const fs::path state_file = f.tmp.path / "state.json";
  write_text_file(state_file, "{}");
  REQUIRE(fs::exists(state_file));
  f.core->on_tool_reset_state(f.dialogs);
  REQUIRE(f.wait_until([&] { return !f.core->tool_busy(); }));
  CHECK_FALSE(fs::exists(state_file));
  CHECK(f.core->tool_result().find("ลบ state") != std::string::npos);
  CHECK_FALSE(f.dialogs.yes_no_calls.empty());
  CHECK(f.dialogs.yes_no_calls[0].title == "ยืนยันการรีเซ็ตสถานะ");
  CHECK(f.dialogs.errors.empty());
}

TEST_CASE("GUI flow: buttons locked while running") {
  FlowFixture f;
  f.core->on_start(f.dialogs);
  REQUIRE(f.wait_until([&] {
    return f.bot->bots_created_count() > 0 && !f.bot->run_calls_snapshot().empty();
  }));
  CHECK_FALSE(f.core->start_enabled());
  CHECK_FALSE(f.core->acc_buttons_enabled());
  CHECK_FALSE(f.core->tool_buttons_enabled());
  CHECK_FALSE(f.core->switch_combo_enabled());
  CHECK_FALSE(f.core->cycles_enabled());
  CHECK_FALSE(f.core->settings_save_enabled());
  CHECK_FALSE(f.core->settings_reset_enabled());
  CHECK(f.core->stop_enabled());
  f.core->on_stop();
  REQUIRE(f.wait_until([&] { return f.core->status() == GuiStatus::Idle; }));
  CHECK(f.core->start_enabled());
  CHECK(f.core->acc_buttons_enabled());
  CHECK(f.core->tool_buttons_enabled());
  CHECK(f.core->switch_combo_enabled());
  CHECK(f.core->settings_save_enabled());
  CHECK(f.core->settings_reset_enabled());
  CHECK_FALSE(f.core->stop_enabled());
  CHECK_FALSE(f.core->cycles_enabled());  // run mode is continuous
  f.core->set_run_mode("cycles");
  CHECK(f.core->cycles_enabled());
}

TEST_CASE("GUI flow: tool screenshot updates result and path (no preview)") {
  FlowFixture f;
  const fs::path shot_path = f.tmp.path / "screenshots" / "fake.png";
  write_text_file(shot_path, "fake");
  f.tool->screenshot_path = path_to_utf8(shot_path);
  f.core->on_tool_screenshot(f.dialogs);
  REQUIRE(f.wait_until([&] { return !f.core->tool_busy(); }));
  CHECK(f.core->tool_result() == "แคปหน้าจอ 2x2 -> " + path_to_utf8(shot_path));
  CHECK(f.dialogs.errors.empty());
}

TEST_CASE("GUI flow: tool failure shows error and updates result") {
  FlowFixture f;
  f.tool->fail_launch = true;
  f.tool->fail_message = "MuMu not found";
  f.core->on_tool_launch(f.dialogs);
  REQUIRE(f.wait_until([&] { return !f.core->tool_busy(); }));
  CHECK(f.core->tool_result() == "ไม่สำเร็จ: MuMu not found");
  REQUIRE(f.dialogs.errors.size() == 1);
  CHECK(f.dialogs.errors[0].title == "เปิด MuMu ไม่สำเร็จ");
  CHECK(f.dialogs.errors[0].message == "MuMu not found");
  CHECK(f.core->start_enabled());
}

TEST_CASE("GUI flow: accounts dirty prompts and reload/ensure behavior") {
  FlowFixture f;
  // dirty accounts + reload asks yes/no; answering no keeps edits
  f.core->add_account(Account{"user3", "user3", "pass3", ""});
  f.dialogs.yes_no_answer = false;
  f.core->on_account_reload(f.dialogs);
  REQUIRE(f.dialogs.yes_no_calls.size() == 1);
  CHECK(f.dialogs.yes_no_calls[0].title == "ยืนยัน");
  CHECK(f.core->accounts().size() == 3);
  CHECK(f.core->accounts_dirty());

  // confirming discards edits and reloads from disk
  f.dialogs.yes_no_answer = true;
  f.core->on_account_reload(f.dialogs);
  CHECK(f.core->accounts().size() == 2);
  CHECK_FALSE(f.core->accounts_dirty());

  // closing with dirty accounts asks yes/no/cancel; cancel aborts close
  f.core->add_account(Account{"user3", "user3", "pass3", ""});
  f.dialogs.yes_no_cancel_answer = std::nullopt;
  CHECK_FALSE(f.core->confirm_close_accounts(f.dialogs));
  CHECK(f.core->accounts_dirty());
  // yes saves before close/start
  f.dialogs.yes_no_cancel_answer = true;
  CHECK(f.core->confirm_close_accounts(f.dialogs));
  CHECK_FALSE(f.core->accounts_dirty());
  CHECK(load_accounts(f.core->accounts_path()).size() == 3);
}

TEST_CASE("GUI flow: settings save/reset and status text") {
  FlowFixture f;
  CHECK(f.core->settings_status() ==
        "แก้ไขได้เมื่อบอทหยุด • ค่าที่บันทึกมีผลเมื่อเริ่มบอทรอบถัดไป");
  CHECK(f.core->setting_values().at("match_threshold") == "0.82");
  f.core->setting_values()["match_threshold"] = "2";
  f.core->on_settings_save(f.dialogs);
  REQUIRE(f.dialogs.errors.size() == 1);
  CHECK(f.dialogs.errors[0].title == "ค่าไม่ถูกต้อง");
  CHECK(f.dialogs.errors[0].message ==
        "match_threshold (0-1]: ต้องมากกว่า 0 และไม่เกิน 1");
  CHECK_FALSE(fs::exists(f.tmp.path / "config.json"));

  f.core->setting_values()["match_threshold"] = "0.9";
  f.core->setting_values()["instance"] = "3";
  f.core->setting_values()["adb_transport"] = "socket";
  f.core->on_settings_save(f.dialogs);
  CHECK(f.dialogs.errors.size() == 1);
  CHECK(f.core->settings_status() ==
        "บันทึก config.json แล้ว — มีผลเมื่อเริ่มบอทรอบถัดไป");
  const Config saved = Config::load();
  CHECK(saved.match_threshold == doctest::Approx(0.9));
  CHECK(saved.instance == 3);
  CHECK(saved.adb_transport == "socket");
  f.core->poll_queue(f.dialogs);
  CHECK(f.core->log_lines().size() >= 1);

  // reset to defaults asks for confirmation, does not write config.json
  f.core->on_settings_reset(f.dialogs);
  REQUIRE_FALSE(f.dialogs.yes_no_calls.empty());
  CHECK(f.dialogs.yes_no_calls.back().title == "ยืนยัน");
  CHECK(f.core->setting_values().at("instance") == "0");
  CHECK(f.core->setting_values().at("adb_transport") == "auto");
  CHECK(f.core->settings_status() == "ตั้งเป็นค่าเริ่มต้นในหน้าจอแล้ว — ยังไม่บันทึก");
  CHECK(Config::load().instance == 3);
}

TEST_CASE("GUI flow: package scan uses current form values and fills candidates") {
  FlowFixture f;
  f.core->setting_values()["instance"] = "4";
  f.core->setting_values()["adb_port"] = "16416";
  f.core->setting_values()["package"] = "com.b.game";
  f.tool->scan_packages_list = {"com.c.other", "com.b.game", "com.a.game"};
  f.tool->scan_foreground = "com.a.game";

  REQUIRE(f.core->scan_packages_enabled());
  f.core->on_scan_packages(f.dialogs);
  REQUIRE(f.wait_until([&] { return f.core->scan_result_ready(); }));
  CHECK(f.dialogs.errors.empty());
  CHECK(f.tool->scan_config.instance == 4);
  CHECK(f.tool->scan_config.adb_port.has_value());
  CHECK(*f.tool->scan_config.adb_port == 16416);

  const PackageScanResult& result = f.core->scan_result();
  CHECK(result.ok);
  CHECK(result.packages.size() == 3);
  CHECK(result.foreground == "com.a.game");

  const auto ordered =
      package_scan_candidates(result.packages, "com.b.game", result.foreground, "");
  REQUIRE(ordered.size() == 3);
  CHECK(ordered[0].name == "com.a.game");
  CHECK(ordered[0].is_foreground);
  CHECK_FALSE(ordered[0].is_current);
  CHECK(ordered[1].name == "com.b.game");
  CHECK(ordered[1].is_current);
  CHECK_FALSE(ordered[1].is_foreground);
  CHECK(ordered[2].name == "com.c.other");

  const auto filtered =
      package_scan_candidates(result.packages, "com.b.game", result.foreground, "  GAME ");
  REQUIRE(filtered.size() == 2);
  CHECK(filtered[0].name == "com.a.game");
  CHECK(filtered[1].name == "com.b.game");
  CHECK(package_scan_candidates(result.packages, "com.b.game", result.foreground, "nope").empty());

  f.core->consume_scan_result();
  CHECK_FALSE(f.core->scan_result_ready());
  CHECK(f.core->scan_packages_enabled());
}

TEST_CASE("GUI flow: package scan failure and invalid form values") {
  FlowFixture f;
  f.core->setting_values()["instance"] = "not-a-number";
  f.core->on_scan_packages(f.dialogs);
  REQUIRE(f.dialogs.errors.size() == 1);
  CHECK(f.dialogs.errors[0].title == "สแกน package ไม่สำเร็จ");
  CHECK_FALSE(f.core->scan_busy());
  CHECK_FALSE(f.core->scan_result_ready());

  f.core->setting_values()["instance"] = "0";
  f.tool->fail_scan = true;
  f.tool->fail_scan_message = "เชื่อมต่อ MuMu ไม่ได้";
  f.core->on_scan_packages(f.dialogs);
  REQUIRE(f.wait_until([&] { return f.dialogs.errors.size() == 2; }));
  CHECK(f.dialogs.errors[1].title == "สแกน package ไม่สำเร็จ");
  CHECK(f.dialogs.errors[1].message == "เชื่อมต่อ MuMu ไม่ได้");
  CHECK_FALSE(f.core->scan_busy());
  CHECK_FALSE(f.core->scan_result_ready());
  CHECK(f.core->scan_packages_enabled());
}

TEST_CASE("GUI flow: state summary and done marks refresh from state.json") {
  FlowFixture f;
  CHECK(f.core->state_current() == "— (ยังไม่เริ่ม / จะเริ่มบัญชีแรก)");
  CHECK(f.core->state_progress() == "ทำเสร็จแล้ว 0/2 บัญชี");
  CHECK(f.core->state_step() == "—");
  write_text_file(
      f.tmp.path / "state.json",
      R"({"current_index": 1, "current_id": "user2", "done_ids": ["user1"],
          "last_screen": "in_game"})");
  f.core->refresh_state_ui();
  CHECK(f.core->state_current() == "#2  user2");
  CHECK(f.core->state_progress() == "ทำเสร็จแล้ว 1/2 บัญชี");
  CHECK(f.core->state_step() == "อยู่ในเกม");
  CHECK(f.core->done_ids().count("user1") == 1);
  CHECK(f.core->done_ids().count("user2") == 0);
}
