#include <doctest/doctest.h>

#include "core/config.h"
#include "core/json_util.h"
#include "core/paths.h"
#include "core/utf8.h"
#include "harvest/ipc.h"
#include "harvest/items.h"
#include "harvest/logic.h"
#include "harvest/paths.h"
#include "harvest/settings.h"
#include "harvest/worker.h"
#include "test_utils.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace hail_hydra;

namespace {

void write_raw(const fs::path& p, const std::string& content) {
  fs::create_directories(p.parent_path());
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

std::string read_raw(const fs::path& p) { return read_file_bytes(p); }

struct AppRootGuard {
  fs::path old_root;
  explicit AppRootGuard(const fs::path& new_root) : old_root(app_root()) {
    set_app_root_for_tests(new_root);
  }
  ~AppRootGuard() { set_app_root_for_tests(old_root); }
};

fs::path find_reference_assets() {
  const fs::path ref = L"D:\\project\\hail-hydra";
  std::error_code ec;
  if (fs::is_directory(ref / L"assets" / L"harvest" / L"icons", ec)) return ref;
  return {};
}

fs::path find_dist_assets() {
#ifdef HAIL_HYDRA_DIST_DIR
  const fs::path dist = fs::path(HAIL_HYDRA_DIST_DIR);
  std::error_code ec;
  if (fs::is_directory(dist / L"modes" / L"harvest" / L"templates" / L"items", ec)) {
    return dist;
  }
#else
  (void)0;
#endif
  return {};
}

}  // namespace

TEST_CASE("HarvestConfig defaults mirror Python") {
  const HarvestConfig cfg;
  CHECK(cfg.instance == 1);
  CHECK_FALSE(cfg.adb_port.has_value());
  CHECK_FALSE(cfg.selected_item.has_value());
  CHECK(cfg.continuous == true);
  CHECK(cfg.max_cycles == 1);
  CHECK(cfg.detect_interval == doctest::Approx(0.8));
  CHECK(cfg.start_cooldown == doctest::Approx(3.0));
  CHECK(cfg.item_tap_delay == doctest::Approx(1.2));
  CHECK(cfg.nav_delay == doctest::Approx(2.5));
  CHECK(cfg.confirm_delay == doctest::Approx(1.5));
  CHECK(cfg.stop_templates.empty());
  CHECK(cfg.nav_templates["menu_open"] == "nav/menu_open");
  CHECK(cfg.nav_templates["life_jobs"] == "nav/life_jobs");
  CHECK(cfg.nav_templates["tab"]["collect"] == "nav/tab_collect");
  CHECK(cfg.nav_templates["tab"]["fishing"] == "nav/tab_fishing");
  CHECK(cfg.nav_templates["tab"]["mining"] == "nav/tab_mining");
  CHECK(cfg.nav_templates["start"]["collect"] == "nav/start_collect");
  CHECK(cfg.nav_templates["start"]["fishing"] == "nav/start_fishing");
  CHECK(cfg.nav_templates["start"]["mining"] == "nav/start_mining");
  CHECK(cfg.nav_templates["gather_prompt"] == "nav/gather_prompt");
  CHECK(cfg.nav_templates["confirm"] == "nav/confirm_gather");
}

TEST_CASE("HarvestConfig config round trip") {
  testutil::TempDir tmp;
  const HarvestPaths paths = HarvestPaths::under(tmp.path / "harvest");
  paths.ensure_dirs();

  HarvestConfig cfg;
  cfg.instance = 2;
  cfg.adb_port = 16416;
  cfg.selected_item = "mining/ore_03";
  cfg.continuous = false;
  cfg.max_cycles = 7;
  cfg.stop_templates = {"nav/stop_full"};
  save_config(cfg, paths.config());

  const std::string raw = read_raw(paths.config());
  CHECK(raw.back() == '\n');
  CHECK(raw.find("\\u") == std::string::npos);  // ensure_ascii=False

  const HarvestConfig loaded = load_config(paths.config());
  CHECK(loaded.instance == 2);
  REQUIRE(loaded.adb_port.has_value());
  CHECK(*loaded.adb_port == 16416);
  REQUIRE(loaded.selected_item.has_value());
  CHECK(*loaded.selected_item == "mining/ore_03");
  CHECK(loaded.continuous == false);
  CHECK(loaded.max_cycles == 7);
  CHECK((loaded.stop_templates == std::vector<std::string>{"nav/stop_full"}));
  CHECK(loaded.nav_templates["start"]["mining"] == "nav/start_mining");

  // to_json includes all fields in the Python to_dict order.
  const Json j = cfg.to_json();
  CHECK(j.contains("detect_interval"));
  CHECK(j.contains("confirm_delay"));
  CHECK(j["adb_port"] == 16416);
  CHECK(j["selected_item"] == "mining/ore_03");
}

TEST_CASE("HarvestConfig corrupt/missing config falls back to defaults") {
  testutil::TempDir tmp;
  const fs::path cfg_path = tmp.path / "harvest" / "config.json";
  write_raw(cfg_path, "{not json");
  const HarvestConfig cfg = load_config(cfg_path);
  CHECK(cfg.instance == 1);
  CHECK(cfg.continuous == true);
  CHECK(load_config(tmp.path / "does_not_exist.json").instance == 1);

  // Non-object JSON also yields defaults.
  write_raw(cfg_path, "[1, 2, 3]");
  CHECK(load_config(cfg_path).instance == 1);

  // BOM + loose coercions.
  write_raw(cfg_path,
            "\xEF\xBB\xBF"
            R"({"instance": "4", "adb_port": "16416", "selected_item": "collect/herb_02",)"
            R"( "continuous": 0, "max_cycles": "3", "detect_interval": "0.25",)"
            R"( "stop_templates": [" nav/a ", "", 123, null]})");
  const HarvestConfig parsed = load_config(cfg_path);
  CHECK(parsed.instance == 4);
  REQUIRE(parsed.adb_port.has_value());
  CHECK(*parsed.adb_port == 16416);
  REQUIRE(parsed.selected_item.has_value());
  CHECK(*parsed.selected_item == "collect/herb_02");
  CHECK(parsed.continuous == false);
  CHECK(parsed.max_cycles == 3);
  CHECK(parsed.detect_interval == doctest::Approx(0.25));
  CHECK((parsed.stop_templates ==
         std::vector<std::string>{" nav/a ", "123", "None"}));
}

TEST_CASE("HarvestConfig partial nav templates merge with defaults") {
  testutil::TempDir tmp;
  const fs::path cfg_path = tmp.path / "harvest" / "config.json";
  write_raw(cfg_path,
            R"({"nav_templates": {"start": {"mining": "custom/start_ore"}, "menu_open": "custom/menu"}})");
  const HarvestConfig cfg = load_config(cfg_path);
  CHECK(cfg.nav_templates["start"]["mining"] == "custom/start_ore");
  CHECK(cfg.nav_templates["start"]["collect"] == "nav/start_collect");
  CHECK(cfg.nav_templates["start"]["fishing"] == "nav/start_fishing");
  CHECK(cfg.nav_templates["tab"]["collect"] == "nav/tab_collect");
  CHECK(cfg.nav_templates["menu_open"] == "custom/menu");
  CHECK(cfg.nav_templates["life_jobs"] == "nav/life_jobs");

  // Python quirk: non-dict tab/start value replaces the dict with a string.
  write_raw(cfg_path, R"({"nav_templates": {"tab": "oops"}})");
  const HarvestConfig weird = load_config(cfg_path);
  CHECK(weird.nav_templates["tab"] == "oops");
  CHECK_FALSE(nav_template_name(weird, "tab", "collect").has_value());
}

TEST_CASE("Harvest template requirements and missing_templates") {
  testutil::TempDir tmp;
  const HarvestPaths paths = HarvestPaths::under(tmp.path / "harvest");
  paths.ensure_dirs();

  HarvestConfig cfg;
  cfg.selected_item = "fishing/meat_02";
  CHECK((required_templates(cfg) ==
         std::vector<std::string>{"items/fishing/meat_02", "nav/start_fishing"}));
  const auto optional = optional_templates(cfg);
  CHECK(std::find(optional.begin(), optional.end(), "nav/tab_fishing") != optional.end());
  CHECK(std::find(optional.begin(), optional.end(), "nav/menu_open") != optional.end());
  CHECK(std::find(optional.begin(), optional.end(), "nav/gather_prompt") != optional.end());
  CHECK(std::find(optional.begin(), optional.end(), "nav/confirm_gather") != optional.end());

  const auto miss = missing_templates(cfg, paths.templates());
  CHECK((miss == std::vector<std::string>{"items/fishing/meat_02", "nav/start_fishing"}));
  for (const auto& name : miss) {
    const fs::path p = paths.templates() / path_from_utf8(name + ".png");
    fs::create_directories(p.parent_path());
    write_raw(p, "\x89PNG\r\n\x1a\n");
  }
  CHECK(missing_templates(cfg, paths.templates()).empty());
  const auto miss_optional = missing_templates(cfg, paths.templates(), true);
  CHECK(std::find(miss_optional.begin(), miss_optional.end(), "nav/tab_fishing") !=
        miss_optional.end());
  // Extension-less / absolute paths also count as existing (like Python _template_exists).
  write_raw(paths.templates() / "nav" / "gather_prompt", "x");
  HarvestConfig cfg2;
  cfg2.selected_item = "fishing/meat_02";
  cfg2.nav_templates["gather_prompt"] = "nav/gather_prompt";
  const auto opt2 = missing_templates(cfg2, paths.templates(), true);
  CHECK(std::find(opt2.begin(), opt2.end(), "nav/gather_prompt") == opt2.end());
}

TEST_CASE("Harvest invalid selection has no required templates") {
  HarvestConfig cfg;
  cfg.selected_item = "collect/nope_99";
  CHECK(required_templates(cfg).empty());
  CHECK(optional_templates(cfg).empty());
  auto [ok, msg] = require_valid_selection(cfg);
  CHECK_FALSE(ok);
  CHECK(msg == "ยังไม่ได้เลือกไอเทมในแท็บ Harvest");

  HarvestConfig unselected;
  auto [ok2, msg2] = require_valid_selection(unselected);
  CHECK_FALSE(ok2);
  CHECK(msg2 == "ยังไม่ได้เลือกไอเทมในแท็บ Harvest");

  HarvestConfig valid;
  valid.selected_item = "collect/herb_01";
  auto [ok3, msg3] = require_valid_selection(valid);
  CHECK(ok3);
  CHECK(msg3.empty());
}

TEST_CASE("Harvest catalog counts and item fields") {
  const auto& cats = harvest_categories();
  REQUIRE(cats.size() == 3);
  CHECK(cats[0].key == "collect");
  CHECK(cats[0].label == "รวบรวม");
  CHECK(cats[1].key == "fishing");
  CHECK(cats[1].label == "ตกปลา");
  CHECK(cats[2].key == "mining");
  CHECK(cats[2].label == "ขุดแร่");

  const auto& items = harvest_items();
  CHECK(items.size() == 26);
  int collect = 0;
  int fishing = 0;
  int mining = 0;
  std::set<std::string> ids;
  for (const auto& item : items) {
    ids.insert(item.id);
    if (item.category == "collect") ++collect;
    else if (item.category == "fishing") ++fishing;
    else if (item.category == "mining") ++mining;
  }
  CHECK(collect == 14);
  CHECK(fishing == 7);
  CHECK(mining == 5);
  CHECK(ids.size() == 26);

  const HarvestItem* first = get_item("collect/herb_01");
  REQUIRE(first != nullptr);
  CHECK(first->name == "herb_01");
  CHECK(first->category == "collect");
  CHECK(first->category_label == "รวบรวม");
  CHECK(first->group == "herb");
  CHECK(first->group_label == "สมุนไพร");
  CHECK(first->index == 1);
  CHECK(first->icon_rel == "collect/herb_01.png");
  CHECK(first->template_name == "items/collect/herb_01");
  CHECK(first->label == "รวบรวม · สมุนไพร #1");

  const HarvestItem* last = get_item("mining/ore_05");
  REQUIRE(last != nullptr);
  CHECK(last->template_name == "items/mining/ore_05");
  CHECK(last->label == "ขุดแร่ · แร่ดิบ #5");

  CHECK(get_item("bad/item") == nullptr);
  CHECK(get_item(std::nullopt) == nullptr);
  CHECK(get_item("") == nullptr);
  CHECK(items_for_category("mining").size() == 5);
  CHECK(harvest_category_by_key("fishing") != nullptr);
  CHECK(harvest_category_by_key("nope") == nullptr);
}

TEST_CASE("Harvest catalog icons and templates exist when assets are present") {
  const fs::path dist = find_dist_assets();
  const fs::path ref = find_reference_assets();
  if (dist.empty() && ref.empty()) {
    MESSAGE("skipping asset existence check: dist and reference assets not available");
    return;
  }
  for (const auto& item : harvest_items()) {
    if (!dist.empty()) {
      CHECK(fs::is_regular_file(dist / "assets" / "harvest" / "icons" / path_from_utf8(item.icon_rel)));
      CHECK(fs::is_regular_file(dist / "modes" / "harvest" / "templates" /
                                path_from_utf8(item.template_name + ".png")));
    }
    if (!ref.empty()) {
      CHECK(fs::is_regular_file(ref / "assets" / "harvest" / "icons" / path_from_utf8(item.icon_rel)));
      CHECK(fs::is_regular_file(ref / "modes" / "harvest" / "templates" /
                                path_from_utf8(item.template_name + ".png")));
    }
  }
}

TEST_CASE("HarvestPaths under/default/ensure_dirs") {
  testutil::TempDir tmp;
  AppRootGuard guard(tmp.path);
  const HarvestPaths paths = default_paths();
  CHECK(paths.root == tmp.path / "modes" / "harvest");
  CHECK(paths.config() == paths.root / "config.json");
  CHECK(paths.status() == paths.root / "status.json");
  CHECK(paths.state() == paths.root / "state.json");
  CHECK(paths.stop_flag() == paths.root / "stop.flag");
  CHECK(paths.pid_file() == paths.root / "worker.pid");
  CHECK(paths.templates() == paths.root / "templates");
  CHECK(paths.icons() == paths.root / "icons");
  paths.ensure_dirs();
  CHECK(fs::is_directory(paths.root));
  CHECK(fs::is_directory(paths.templates()));
  CHECK(fs::is_directory(paths.icons()));

  const HarvestPaths custom = HarvestPaths::under(tmp.path / "a" / "b");
  custom.ensure_dirs();
  CHECK(fs::is_directory(tmp.path / "a" / "b" / "templates"));
}

TEST_CASE("Harvest IPC status round trip and corruption") {
  testutil::TempDir tmp;
  const HarvestPaths paths = HarvestPaths::under(tmp.path / "harvest");
  write_status(paths.status(), Json::object({{"pid", 123}, {"state", "running"}, {"message", "ok"}}));
  const auto data = read_status(paths.status());
  REQUIRE(data.has_value());
  CHECK((*data)["pid"] == 123);
  CHECK((*data)["state"] == "running");
  CHECK((*data)["message"] == "ok");
  CHECK(data->contains("updated_at"));
  CHECK((*data)["updated_at"].is_number());
  CHECK(read_raw(paths.status()).back() == '\n');

  write_raw(paths.status(), "oops");
  CHECK_FALSE(read_status(paths.status()).has_value());
  write_raw(paths.status(), "[1, 2, 3]");
  CHECK_FALSE(read_status(paths.status()).has_value());
  CHECK_FALSE(read_status(tmp.path / "missing.json").has_value());
}

TEST_CASE("Harvest IPC stop flag") {
  testutil::TempDir tmp;
  const HarvestPaths paths = HarvestPaths::under(tmp.path / "harvest");
  CHECK_FALSE(stop_requested(paths));
  request_stop(paths);
  CHECK(stop_requested(paths));
  CHECK(fs::is_regular_file(paths.stop_flag()));
  const auto flag = try_parse_json(read_raw(paths.stop_flag()));
  REQUIRE(flag.has_value());
  CHECK(flag->contains("requested_at"));
  CHECK((*flag)["requested_at"].is_number());
  clear_stop(paths);
  CHECK_FALSE(stop_requested(paths));
  clear_stop(paths);  // clearing missing flag is a no-op
}

TEST_CASE("Harvest IPC pid file round trip and pid_alive") {
  testutil::TempDir tmp;
  const HarvestPaths paths = HarvestPaths::under(tmp.path / "harvest");
  paths.ensure_dirs();
  write_pid(paths.pid_file(), 4321);
  CHECK(read_pid(paths.pid_file()) == 4321);
  CHECK(read_raw(paths.pid_file()) == "4321\n");
  remove_pid(paths.pid_file(), 9999);  // different pid: keep
  CHECK(read_pid(paths.pid_file()) == 4321);
  remove_pid(paths.pid_file(), 4321);
  CHECK_FALSE(read_pid(paths.pid_file()).has_value());

  // read_pid tolerates surrounding whitespace and trailing tokens like Python split().
  write_raw(paths.pid_file(), "  12345 extra\n");
  CHECK(read_pid(paths.pid_file()) == 12345);
  write_raw(paths.pid_file(), "not-a-pid");
  CHECK_FALSE(read_pid(paths.pid_file()).has_value());
  write_raw(paths.pid_file(), "");
  CHECK_FALSE(read_pid(paths.pid_file()).has_value());

  CHECK(pid_alive(static_cast<int>(GetCurrentProcessId())));
  CHECK_FALSE(pid_alive(std::nullopt));
  CHECK_FALSE(pid_alive(-1));
  CHECK_FALSE(pid_alive(0));
}

TEST_CASE("Harvest StatusWriter updates, error merge rules and heartbeat") {
  testutil::TempDir tmp;
  const HarvestPaths paths = HarvestPaths::under(tmp.path / "harvest");
  paths.ensure_dirs();

  StatusWriter writer(paths);
  {
    Json changes = Json::object();
    changes["state"] = "running";
    changes["message"] = "hello";
    changes["cycles"] = 2;
    writer.update(changes);
  }
  auto data = read_status(paths.status());
  REQUIRE(data.has_value());
  CHECK((*data)["pid"] == static_cast<int>(GetCurrentProcessId()));
  CHECK((*data)["state"] == "running");
  CHECK((*data)["message"] == "hello");
  CHECK((*data)["cycles"] == 2);
  CHECK((*data)["error"].is_null());
  CHECK((*data)["heartbeat"].is_number());
  CHECK((*data)["updated_at"].is_number());

  // state=error keeps the provided error; state!=error without "error" clears it.
  {
    Json changes = Json::object();
    changes["state"] = "error";
    changes["message"] = "bad";
    changes["error"] = "bad";
    writer.update(changes);
  }
  data = read_status(paths.status());
  REQUIRE(data.has_value());
  CHECK((*data)["state"] == "error");
  CHECK((*data)["error"] == "bad");

  {
    Json changes = Json::object();
    changes["cycles"] = 4;  // no "state": error stays untouched
    writer.update(changes);
  }
  data = read_status(paths.status());
  REQUIRE(data.has_value());
  CHECK((*data)["cycles"] == 4);
  CHECK((*data)["error"] == "bad");

  {
    Json changes = Json::object();
    changes["state"] = "stopped";
    changes["message"] = "done";
    changes["error"] = nullptr;
    writer.update(changes);
  }
  data = read_status(paths.status());
  REQUIRE(data.has_value());
  CHECK((*data)["state"] == "stopped");
  CHECK((*data)["error"].is_null());

  // Heartbeat thread rewrites status every 1s while running.
  const double before = (*data)["updated_at"].get<double>();
  writer.start();
  std::this_thread::sleep_for(std::chrono::milliseconds(1250));
  auto beat = read_status(paths.status());
  REQUIRE(beat.has_value());
  CHECK((*beat)["updated_at"].get<double>() > before);
  CHECK((*beat)["state"] == "starting");
  writer.stop();
  const double after_stop = (*beat)["updated_at"].get<double>();
  std::this_thread::sleep_for(std::chrono::milliseconds(1100));
  auto stopped = read_status(paths.status());
  REQUIRE(stopped.has_value());
  CHECK((*stopped)["updated_at"].get<double>() == doctest::Approx(after_stop));
}

TEST_CASE("Harvest worker override semantics mirror worker.py") {
  HarvestConfig cfg;
  cfg.instance = 1;
  cfg.selected_item = "collect/herb_01";
  cfg.continuous = true;
  cfg.max_cycles = 1;

  HarvestWorkerArgs args;
  args.max_cycles = 5;
  apply_worker_overrides(cfg, args);
  CHECK(cfg.max_cycles == 5);
  CHECK(cfg.continuous == false);  // --max-cycles without --continuous forces cycles mode

  cfg.continuous = false;
  args = HarvestWorkerArgs{};
  args.continuous = true;
  apply_worker_overrides(cfg, args);
  CHECK(cfg.continuous == true);

  args = HarvestWorkerArgs{};
  args.max_cycles = 0;
  args.instance = -3;
  args.adb_port = 16416;
  args.item = "mining/ore_03";
  apply_worker_overrides(cfg, args);
  CHECK(cfg.max_cycles == 1);
  CHECK(cfg.instance == 0);
  REQUIRE(cfg.adb_port.has_value());
  CHECK(*cfg.adb_port == 16416);
  REQUIRE(cfg.selected_item.has_value());
  CHECK(*cfg.selected_item == "mining/ore_03");

  args = HarvestWorkerArgs{};
  args.item = "";
  apply_worker_overrides(cfg, args);
  CHECK(*cfg.selected_item == "mining/ore_03");  // empty --item is falsy in Python

  args = HarvestWorkerArgs{};
  args.continuous = true;
  args.instance = 4;
  apply_worker_overrides(cfg, args);
  CHECK(cfg.continuous == true);
  CHECK(cfg.instance == 4);
}

TEST_CASE("Harvest worker dry-run validates config/templates without status or pid") {
  testutil::TempDir tmp;
  AppRootGuard guard(tmp.path / "app");
  const HarvestPaths paths = HarvestPaths::under(tmp.path / "cfgdir");
  paths.ensure_dirs();

  HarvestConfig cfg;
  cfg.instance = 2;
  cfg.selected_item = "collect/herb_01";
  save_config(cfg, paths.config());

  // Missing templates -> exit 2, dry-run does not write status.json.
  int code = worker_main({"--dry-run", "--config", path_to_utf8(paths.config())});
  CHECK(code == 2);
  CHECK_FALSE(fs::exists(paths.status()));
  CHECK_FALSE(fs::exists(paths.pid_file()));

  // Create required templates -> dry-run succeeds.
  for (const auto& name : required_templates(cfg)) {
    const fs::path p = paths.templates() / path_from_utf8(name + ".png");
    fs::create_directories(p.parent_path());
    write_raw(p, "x");
  }
  code = worker_main({"--dry-run", "--config", path_to_utf8(paths.config())});
  CHECK(code == 0);
  CHECK_FALSE(fs::exists(paths.status()));
  CHECK_FALSE(fs::exists(paths.pid_file()));

  // Invalid item override -> exit 2.
  code = worker_main(
      {"--dry-run", "--config", path_to_utf8(paths.config()), "--item", "bad/item"});
  CHECK(code == 2);

  // --config uses cfg_path.parent() and always loads <parent>/config.json.
  const fs::path custom_name = paths.root / "custom-name.json";
  code = worker_main({"--dry-run", "--config", path_to_utf8(custom_name)});
  CHECK(code == 0);
  harvest_logger().close_file();

  const fs::path log_dir = tmp.path / "app" / "logs";
  CHECK(fs::is_directory(log_dir));
  bool found_log = false;
  for (const auto& entry : fs::directory_iterator(log_dir)) {
    if (entry.path().filename().wstring().rfind(L"harvest_", 0) == 0 &&
        entry.path().extension() == L".log") {
      found_log = true;
      const std::string text = read_raw(entry.path());
      CHECK(text.find("dry-run ผ่าน") != std::string::npos);
    }
  }
  CHECK(found_log);
}

TEST_CASE("Harvest worker validation errors write error status without pid lock") {
  testutil::TempDir tmp;
  AppRootGuard guard(tmp.path / "app");
  const HarvestPaths paths = HarvestPaths::under(tmp.path / "cfgdir");
  paths.ensure_dirs();

  HarvestConfig cfg;
  cfg.instance = 3;
  cfg.selected_item = "collect/herb_01";
  save_config(cfg, paths.config());

  // Invalid selection (not dry-run): status error, no pid file.
  int code = worker_main({"--config", path_to_utf8(paths.config()), "--item", "bad/item"});
  CHECK(code == 2);
  auto st = read_status(paths.status());
  REQUIRE(st.has_value());
  CHECK((*st)["state"] == "error");
  CHECK((*st)["message"] == "ยังไม่ได้เลือกไอเทมในแท็บ Harvest");
  CHECK((*st)["error"] == "ยังไม่ได้เลือกไอเทมในแท็บ Harvest");
  CHECK((*st)["selected_item"].is_null());
  CHECK((*st)["instance"].is_null());
  CHECK((*st)["pid"] == static_cast<int>(GetCurrentProcessId()));
  CHECK_FALSE(fs::exists(paths.pid_file()));

  // Missing required templates: status error includes selection/instance.
  fs::remove(paths.status());
  code = worker_main({"--config", path_to_utf8(paths.config())});
  CHECK(code == 2);
  st = read_status(paths.status());
  REQUIRE(st.has_value());
  CHECK((*st)["state"] == "error");
  CHECK((*st)["message"] ==
        "ไม่พบ template ที่จำเป็น: items/collect/herb_01, nav/start_collect");
  CHECK((*st)["error"] ==
        "ไม่พบ template ที่จำเป็น: items/collect/herb_01, nav/start_collect");
  CHECK((*st)["selected_item"] == "collect/herb_01");
  CHECK((*st)["instance"] == 3);
  CHECK_FALSE(fs::exists(paths.pid_file()));
  harvest_logger().close_file();
}

TEST_CASE("Harvest worker refuses to run when worker.pid points at a live process") {
  testutil::TempDir tmp;
  AppRootGuard guard(tmp.path / "app");
  const HarvestPaths paths = HarvestPaths::under(tmp.path / "cfgdir");
  paths.ensure_dirs();

  HarvestConfig cfg;
  cfg.selected_item = "collect/herb_01";
  save_config(cfg, paths.config());
  for (const auto& name : required_templates(cfg)) {
    const fs::path p = paths.templates() / path_from_utf8(name + ".png");
    fs::create_directories(p.parent_path());
    write_raw(p, "x");
  }

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  std::wstring cmd = L"ping.exe -n 10 127.0.0.1";
  const BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                                 nullptr, nullptr, &si, &pi);
  REQUIRE(ok != 0);
  write_pid(paths.pid_file(), static_cast<int>(pi.dwProcessId));

  const int code = worker_main({"--config", path_to_utf8(paths.config())});
  CHECK(code == 3);
  CHECK_FALSE(fs::exists(paths.status()));
  CHECK(read_pid(paths.pid_file()) == static_cast<int>(pi.dwProcessId));

  TerminateProcess(pi.hProcess, 1);
  WaitForSingleObject(pi.hProcess, 5000);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  harvest_logger().close_file();
}
