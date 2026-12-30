#include <doctest/doctest.h>

#include "core/accounts.h"
#include "core/config.h"
#include "core/imgio.h"
#include "core/json_util.h"
#include "core/logging.h"
#include "core/paths.h"
#include "core/state.h"
#include "core/utf8.h"
#include "test_utils.h"
#include "vision/vision.h"

#include <opencv2/core.hpp>

#include <filesystem>
#include <fstream>
#include <regex>
#include <string>

namespace fs = std::filesystem;
using namespace hail_hydra;

namespace {

void write_raw(const fs::path& p, const std::string& content) {
  fs::create_directories(p.parent_path());
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

std::string read_raw(const fs::path& p) {
  return read_file_bytes(p);
}

}  // namespace

TEST_CASE("Config defaults: Phase 6 target defaults (legacy still selectable)") {
  const Config c;
  CHECK(c.mumu_dir == R"(C:\Program Files\Netease\MuMuPlayer)");
  CHECK(c.instance == 0);
  CHECK_FALSE(c.adb_port.has_value());
  CHECK(c.package == "com.ggv.roworldsea.aos");
  CHECK(c.server_name == "Stormy Knight");
  CHECK((c.server_tabs == std::vector<std::string>{"Prontera", "Morroc", "Geffen"}));
  CHECK(c.templates_dir == "templates");
  CHECK(c.screenshots_dir == "screenshots");
  CHECK(c.logs_dir == "logs");
  CHECK(c.match_threshold == doctest::Approx(0.82));
  CHECK(c.delay_min == doctest::Approx(0.25));
  CHECK(c.delay_max == doctest::Approx(0.6));
  CHECK(c.sleep_scale == doctest::Approx(0.4));
  CHECK(c.check_interval == doctest::Approx(0.3));
  CHECK(c.stuck_timeout == doctest::Approx(60.0));
  CHECK((c.quest_click_point == std::array<int, 2>{230, 285}));
  CHECK(c.quest_click_interval == doctest::Approx(2.5));
  CHECK((c.dialogue_skip_point == std::array<int, 2>{1495, 40}));
  CHECK(c.screenshots_max_files == 200);
  CHECK(c.screenshots_max_age_days == 7);
  // SPEC.md section 5 target defaults after Phase 6
  CHECK(c.adb_transport == "auto");
  CHECK(c.foreground_cache_ms == 0);
  CHECK(c.match_threads == 0);
  CHECK(c.ocr_backend == "auto");
  // Legacy values remain valid config inputs.
  const Config legacy = Config::from_json(Json::parse(
      R"({"adb_transport":"process","foreground_cache_ms":0,"match_threads":1,"ocr_backend":"powershell"})"));
  CHECK(legacy.adb_transport == "process");
  CHECK(legacy.match_threads == 1);
  CHECK(legacy.ocr_backend == "powershell");
}

TEST_CASE("Config load: missing file -> defaults, BOM and unknown keys") {
  testutil::TempDir tmp;
  const auto missing = tmp.path / "nope.json";
  CHECK(Config::load(missing).instance == 0);

  const auto p = tmp.path / "config.json";
  const std::string body =
      "\xEF\xBB\xBF" // UTF-8 BOM
      R"({"instance": 3, "package": "com.example.game", "adb_port": 16416,)"
      R"( "quest_click_point": [10, 20], "custom_key": {"a": 1}, "unknown": [1,2],)"
      R"( "match_threshold": 0.9, "adb_transport": "socket", "match_threads": 4})";
  write_raw(p, body);
  Config c = Config::load(p);
  CHECK(c.instance == 3);
  CHECK(c.package == "com.example.game");
  REQUIRE(c.adb_port.has_value());
  CHECK(*c.adb_port == 16416);
  CHECK((c.quest_click_point == std::array<int, 2>{10, 20}));
  CHECK(c.match_threshold == doctest::Approx(0.9));
  // Unspecified keys keep defaults.
  CHECK(c.delay_min == doctest::Approx(0.25));
  CHECK((c.server_tabs == std::vector<std::string>{"Prontera", "Morroc", "Geffen"}));
  CHECK(c.adb_transport == "socket");
  CHECK(c.match_threads == 4);
  CHECK(c.ocr_backend == "auto");
}

TEST_CASE("Config load rejects invalid JSON") {
  testutil::TempDir tmp;
  const auto p = tmp.path / "config.json";
  write_raw(p, "{not json");
  CHECK_THROWS_AS(Config::load(p), std::runtime_error);
}

TEST_CASE("Config save preserves unknown keys and round-trips") {
  testutil::TempDir tmp;
  const auto p = tmp.path / "config.json";
  write_raw(p, R"({"instance": 3, "custom_key": {"a": 1}})");
  Config c = Config::load(p);
  c.instance = 5;
  c.server_tabs = {"A", "B"};
  c.save(p);
  const std::string text = read_raw(p);
  CHECK(text.back() == '\n');
  CHECK(text.find("\"custom_key\"") != std::string::npos);
  CHECK(text.find("\\u") == std::string::npos);  // no escaping
  const Json data = Json::parse(text);
  CHECK(data["instance"] == 5);
  CHECK(data["custom_key"] == Json::parse(R"({"a": 1})"));
  CHECK(data["server_tabs"] == Json::parse(R"(["A", "B"])"));
  CHECK(data["package"] == c.package);
  CHECK(data["adb_transport"] == "auto");
  CHECK(data["ocr_backend"] == "auto");
  CHECK(Config::load(p).instance == 5);
  // No temp files left behind
  int files = 0;
  for (const auto& entry : fs::directory_iterator(tmp.path)) {
    (void)entry;
    ++files;
  }
  CHECK(files == 1);
}

TEST_CASE("Config save creates new nested file and recovers from corrupt JSON") {
  testutil::TempDir tmp;
  const auto nested = tmp.path / "new" / "config.json";
  Config c;
  c.instance = 2;
  c.save(nested);
  REQUIRE(fs::exists(nested));
  CHECK(Config::load(nested).instance == 2);

  const auto corrupt = tmp.path / "corrupt.json";
  write_raw(corrupt, "{not json");
  c.save(corrupt);
  const Json data = Json::parse(read_raw(corrupt));
  CHECK(data["package"] == c.package);
  CHECK(data["instance"] == 2);
}

TEST_CASE("Config save writes UTF-8 without escaping and keeps field order") {
  testutil::TempDir tmp;
  const auto p = tmp.path / "config.json";
  Config c;
  c.server_name = "Stormy Knight";
  c.save(p);
  const Json data = Json::parse(read_raw(p));
  const std::vector<std::string> expected_keys = {
      "mumu_dir", "instance", "adb_port", "package", "server_name", "server_tabs",
      "templates_dir", "screenshots_dir", "logs_dir", "match_threshold", "delay_min",
      "delay_max", "sleep_scale", "check_interval", "stuck_timeout", "quest_click_point",
      "quest_click_interval", "dialogue_skip_point", "screenshots_max_files",
      "screenshots_max_age_days", "adb_transport", "foreground_cache_ms", "match_threads",
      "ocr_backend"};
  std::vector<std::string> actual_keys;
  for (auto it = data.begin(); it != data.end(); ++it) actual_keys.push_back(it.key());
  CHECK(actual_keys == expected_keys);
}

TEST_CASE("State defaults, load merge, save and update") {
  testutil::TempDir tmp;
  const auto p = tmp.path / "state.json";
  const Json d = load_state(p);
  CHECK(d["current_index"] == -1);
  CHECK(d["current_id"] == "");
  CHECK(d["done_ids"].is_array());
  CHECK(d["trial_entered_ids"].is_array());
  CHECK(d["class2_pending"] == false);
  CHECK(d["switch_phase"].is_null());
  CHECK(d["target_index"].is_null());
  CHECK(d["last_screen"] == "");

  write_raw(p, std::string("\xEF\xBB\xBF") +
                   R"({"current_index": 2, "current_id": "bob", "done_ids": ["a"],
      "class2_pending": true, "unknown_key": 123, "trial_entered_ids": "oops"})");
  Json loaded = load_state(p);
  CHECK(loaded["current_index"] == 2);
  CHECK(loaded["current_id"] == "bob");
  CHECK(loaded["done_ids"] == Json::parse(R"(["a"])"));
  CHECK(loaded["class2_pending"] == true);
  CHECK_FALSE(loaded.contains("unknown_key"));  // only known keys merged
  CHECK(loaded["trial_entered_ids"].is_array());  // non-list forced to []

  const Json saved =
      update_state(Json::object({{"switch_phase", "goto_login"}, {"target_index", 3}}), p);
  CHECK(saved["switch_phase"] == "goto_login");
  CHECK(saved["target_index"] == 3);
  CHECK(saved["current_index"] == 2);
  const std::string updated = saved["updated_at"].get<std::string>();
  CHECK(std::regex_match(updated, std::regex(R"(\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2})")));
  CHECK(read_raw(p).back() == '\n');

  write_raw(p, "broken{");
  CHECK(load_state(p)["current_index"] == -1);
}

TEST_CASE("Accounts txt: round trip, comments, notes and duplicates") {
  testutil::TempDir tmp;
  const auto p = tmp.path / "accounts.txt";
  std::vector<Account> accounts = {
      Account{"a@x.com", "a@x.com", "p1", "main"},
      Account{"b@x.com", "b@x.com", "p2", ""},
  };
  save_accounts(accounts, p);
  CHECK(read_raw(p) == "a@x.com,p1,main\nb@x.com,p2\n");
  auto loaded = load_accounts(p);
  REQUIRE(loaded.size() == 2);
  CHECK(loaded[0].name == "a@x.com");
  CHECK(loaded[0].password == "p1");
  CHECK(loaded[0].note == "main");
  CHECK(loaded[1].note == "");

  // BOM + comments + blank lines + duplicate id -> #2 + comma in note
  write_raw(p,
            "\xEF\xBB\xBF# header 1\n# header 2\n\n  id1 , pw1 , note,with,comma \nid1,pw2\n");
  loaded = load_accounts(p);
  REQUIRE(loaded.size() == 2);
  CHECK(loaded[0].id == "id1");
  CHECK(loaded[0].password == "pw1");
  CHECK(loaded[0].note == "note,with,comma");
  CHECK(loaded[1].name == "id1#2");
  CHECK(loaded[1].id == "id1");

  // Save preserves leading comments and replaces old accounts
  save_accounts({Account{"new", "new", "pw", "n"}}, p);
  const std::string text = read_raw(p);
  CHECK(text == "# header 1\n# header 2\nnew,pw,n\n");

  // No temp files left behind
  int files = 0;
  for (const auto& entry : fs::directory_iterator(tmp.path)) {
    (void)entry;
    ++files;
  }
  CHECK(files == 1);
}

TEST_CASE("Accounts txt errors") {
  testutil::TempDir tmp;
  const auto p = tmp.path / "accounts.txt";
  write_raw(p, "ok,pass\nbrokenline\n");
  CHECK_THROWS_WITH_AS(load_accounts(p), doctest::Contains("บรรทัดที่ 2"), std::runtime_error);
  write_raw(p, "# only comments\n\n");
  CHECK_THROWS_AS(load_accounts(p), std::runtime_error);
  write_raw(p, "id,pass,note\r\nid2,pass2\r\n");
  CHECK(load_accounts(p).size() == 2);
}

TEST_CASE("Accounts json: round trip and validation") {
  testutil::TempDir tmp;
  const auto p = tmp.path / "accounts.json";
  save_accounts({Account{"main", "id1", "pw1", "nk"}}, p);
  const Json data = Json::parse(read_raw(p));
  CHECK(data["accounts"].size() == 1);
  CHECK(data["accounts"][0]["name"] == "main");
  CHECK(data["accounts"][0]["id"] == "id1");
  CHECK(data["accounts"][0]["password"] == "pw1");
  CHECK(data["accounts"][0]["note"] == "nk");
  const auto loaded = load_accounts(p);
  REQUIRE(loaded.size() == 1);
  CHECK(loaded[0].name == "main");
  CHECK(loaded[0].note == "nk");

  write_raw(p, R"({"accounts": [{"name": "x", "id": "", "password": "p"}]})");
  CHECK_THROWS_AS(load_accounts(p), std::runtime_error);
  write_raw(p, R"({"accounts": [{"name": "x", "id": "a", "password": "p"},
                               {"name": "x", "id": "b", "password": "q"}]})");
  CHECK_THROWS_WITH_AS(load_accounts(p), doctest::Contains("ชื่อบัญชีซ้ำ"), std::runtime_error);
  write_raw(p, R"({"no_accounts": []})");
  CHECK_THROWS_AS(load_accounts(p), std::runtime_error);
  write_raw(p, "[{\"id\": \"a\", \"password\": \"p\"}]");
  const auto bare = load_accounts(p);
  REQUIRE(bare.size() == 1);
  CHECK(bare[0].name == "account1");
}

TEST_CASE("Accounts save validation and mask_secret") {
  testutil::TempDir tmp;
  const auto p = tmp.path / "accounts.txt";
  CHECK_THROWS_AS(save_accounts({}, p), std::runtime_error);
  CHECK_THROWS_AS(save_accounts({Account{"x", "", "p", ""}}, p), std::runtime_error);
  CHECK_THROWS_AS(save_accounts({Account{"x", "a", "", ""}}, p), std::runtime_error);
  CHECK_THROWS_AS(save_accounts({Account{"x", "a,b", "p", ""}}, p), std::runtime_error);
  CHECK_THROWS_AS(save_accounts({Account{"x", "a", "p,q", ""}}, p), std::runtime_error);
  CHECK_THROWS_AS(save_accounts({Account{"x", "a\nb", "p", ""}}, p), std::runtime_error);
  CHECK_THROWS_AS(save_accounts({Account{"x", "a", "p", ""}, Account{"x", "b", "q", ""}}, p),
                  std::runtime_error);
  CHECK_FALSE(fs::exists(p));

  CHECK(mask_secret("") == "");
  CHECK(mask_secret("a") == "*");
  CHECK(mask_secret("ab") == "**");
  CHECK(mask_secret("abc") == "a*c");
  CHECK(mask_secret("password") == "p******d");
  // UTF-8 code points, not bytes
  CHECK(mask_secret("ทดสอบ") == "ท***บ");
}

TEST_CASE("resolve_accounts_path_in prefers txt then json inside a directory") {
  testutil::TempDir tmp;
  CHECK_THROWS_AS(resolve_accounts_path_in(tmp.path), std::runtime_error);
  write_raw(tmp.path / "accounts.json", "{}");
  CHECK(resolve_accounts_path_in(tmp.path).filename() == "accounts.json");
  write_raw(tmp.path / "accounts.txt", "a,b\n");
  CHECK(resolve_accounts_path_in(tmp.path).filename() == "accounts.txt");
}

TEST_CASE("resolve_accounts_path precedence") {
  testutil::TempDir tmp;
  set_app_root_for_tests(tmp.path);
  struct Restore {
    ~Restore() { set_app_root_for_tests({}); }
  } restore;

  CHECK_THROWS_AS(resolve_accounts_path(), std::runtime_error);
  write_raw(tmp.path / "accounts.json", "{}");
  CHECK(resolve_accounts_path().filename() == "accounts.json");
  write_raw(tmp.path / "accounts.txt", "a,b\n");
  CHECK(resolve_accounts_path().filename() == "accounts.txt");
  const auto explicit_path = tmp.path / "custom.json";
  CHECK(resolve_accounts_path(explicit_path) == explicit_path);
}

TEST_CASE("find_exe search order matches Python") {
  testutil::TempDir tmp;
  const auto m = tmp.path / "MuMu";
  fs::create_directories(m / "shell");
  fs::create_directories(m / "nx_device" / "10" / "shell");
  fs::create_directories(m / "nx_device" / "2" / "shell");
  fs::create_directories(m / "aaa" / "shell");
  write_raw(m / "zzz" / "adb.exe", "recursive");

  // recursive fallback finds zzz/adb.exe
  auto hit = find_exe(m, {"adb.exe"});
  REQUIRE(hit.has_value());
  CHECK(hit->parent_path().filename() == "zzz");

  write_raw(m / "aaa" / "shell" / "adb.exe", "aaa");
  hit = find_exe(m, {"adb.exe"});
  CHECK(hit->parent_path().parent_path().filename() == "aaa");

  write_raw(m / "nx_device" / "10" / "shell" / "adb.exe", "10");
  hit = find_exe(m, {"adb.exe"});
  CHECK(hit->parent_path().parent_path().filename() == "10");  // "10" < "2" lexicographically

  write_raw(m / "nx_device" / "2" / "shell" / "adb.exe", "2");
  hit = find_exe(m, {"adb.exe"});
  CHECK(hit->parent_path().parent_path().filename() == "10");

  write_raw(m / "shell" / "adb.exe", "shell");
  hit = find_exe(m, {"adb.exe"});
  CHECK(hit->parent_path().filename() == "shell");

  write_raw(m / "nx_main" / "adb.exe", "nx_main");
  hit = find_exe(m, {"adb.exe"});
  CHECK(hit->parent_path().filename() == "nx_main");

  CHECK_FALSE(find_exe(tmp.path / "missing", {"adb.exe"}).has_value());
}

TEST_CASE("Unicode paths for images and templates") {
  testutil::TempDir tmp;
  const auto thai_dir = tmp.path / L"bot เกาอั๊ปเกรดเสื้อ" / L"hail-hydra";
  const auto img_path = thai_dir / L"ทดสอบ.png";
  cv::Mat img(12, 20, CV_8UC3, cv::Scalar(0, 0, 255));
  CHECK(imwrite_unicode(img_path, img));
  auto loaded = imread_unicode(img_path);
  REQUIRE(loaded.has_value());
  CHECK(loaded->rows == 12);
  CHECK(loaded->cols == 20);
  CHECK(loaded->channels() == 3);
  CHECK(loaded->at<cv::Vec3b>(0, 0) == cv::Vec3b(0, 0, 255));
  CHECK_FALSE(imread_unicode(thai_dir / "missing.png").has_value());

  const auto tpl_dir = thai_dir / "templates";
  fs::create_directories(tpl_dir);
  const auto fixtures = testutil::fixtures_dir() / "templates";
  fs::copy_file(fixtures / "auto_label_on.png", tpl_dir / "auto_label_on.png");
  fs::copy_file(fixtures / "auto_label_on.json", tpl_dir / "auto_label_on.json");
  Vision vision(tpl_dir, 0.82);
  const TemplateInfo& info = vision.load("auto_label_on");
  CHECK(info.w == 58);
  CHECK(info.h == 19);
  CHECK(info.mode == "white_text");
  cv::Mat blank(200, 300, CV_8UC3, cv::Scalar(0, 0, 0));
  CHECK_FALSE(vision.find(blank, "auto_label_on").has_value());
}

TEST_CASE("state/config/accounts can live beside a Thai exe path") {
  testutil::TempDir tmp;
  const auto root = tmp.path / L"โฟลเดอร์ไทย";
  fs::create_directories(root);
  set_app_root_for_tests(root);
  struct Restore {
    ~Restore() { set_app_root_for_tests({}); }
  } restore;
  CHECK(config_path() == root / "config.json");
  CHECK(state_path() == root / "state.json");
  CHECK(accounts_txt_path() == root / "accounts.txt");
  CHECK(harvest_accounts_txt_path() == root / "modes" / "harvest" / "accounts.txt");
  CHECK(harvest_accounts_json_path() == root / "modes" / "harvest" / "accounts.json");
  CHECK(harvest_state_path() == root / "modes" / "harvest" / "state.json");
  Config c;
  c.instance = 4;
  c.save();
  CHECK(Config::load().instance == 4);
  Json st = update_state(Json::object({{"current_id", "someone"}}));
  CHECK(st["current_id"] == "someone");
  CHECK(load_state()["current_id"] == "someone");
  save_accounts({Account{"n", "id", "pw", ""}});
  CHECK(load_accounts().size() == 1);
}

TEST_CASE("Logger file stays readable while open (GUI live harvest log)") {
  testutil::TempDir tmp;
  Logger log;
  const fs::path path = tmp.path / "logs" / "harvest_20261230.log";
  log.configure_file(path, false);
  log.info("bot.harvest", "สวัสดี live log");
  const std::string live = read_file_bytes(path);
  CHECK(live.find("สวัสดี live log") != std::string::npos);
  log.warning("bot.harvest", "line 2");
  CHECK(read_file_bytes(path).find("line 2") != std::string::npos);
  log.close_file();
}
