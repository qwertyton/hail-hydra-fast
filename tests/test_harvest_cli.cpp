#include <doctest/doctest.h>

#include "core/config.h"
#include "core/imgio.h"
#include "core/json_util.h"
#include "core/utf8.h"
#include "device/win_process.h"
#include "harvest/ipc.h"
#include "harvest/paths.h"
#include "harvest/settings.h"
#include "test_utils.h"

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace hail_hydra;

namespace {

fs::path dist_exe() {
#ifdef HAIL_HYDRA_DIST_DIR
  return fs::path(HAIL_HYDRA_DIST_DIR) / "hail-hydra.exe";
#else
  return fs::current_path() / "dist" / "hail-hydra.exe";
#endif
}

void write_raw(const fs::path& p, const std::string& content) {
  fs::create_directories(p.parent_path());
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

std::string fixture_screen(const char* name) {
  return path_to_utf8(testutil::fixtures_dir() / "screenshots" / name);
}

bool contains(const std::string& haystack, const std::string& needle) {
  return haystack.find(needle) != std::string::npos;
}

struct HarvestCliSandbox {
  testutil::TempDir tmp;
  fs::path root;

  HarvestCliSandbox() {
    root = tmp.path / "app";
    fs::create_directories(root / "templates");
    REQUIRE(fs::exists(dist_exe()));
    fs::copy_file(dist_exe(), root / "hail-hydra.exe");
  }

  ProcessResult run(const std::vector<std::string>& args, double timeout_sec = 60.0) {
    return run_process(root / "hail-hydra.exe", args, timeout_sec);
  }

  fs::path harvest_dir() const { return root / "modes" / "harvest"; }

  void write_harvest_config(const fs::path& dir, const HarvestConfig& cfg) {
    save_config(cfg, dir / "config.json");
  }

  void create_required_templates(const fs::path& harvest_dir_arg) {
    const fs::path tpl = harvest_dir_arg / "templates";
    for (const auto& name : {"items/collect/herb_01", "nav/start_collect"}) {
      write_raw(tpl / path_from_utf8(std::string(name) + ".png"), "x");
    }
  }
};

}  // namespace

TEST_CASE("Harvest CLI: harvest-worker --help and usage errors") {
  HarvestCliSandbox sb;

  auto help = sb.run({"harvest-worker", "--help"});
  CHECK(help.exit_code == 0);
  CHECK(contains(help.stdout_data, "usage: hail-hydra harvest-worker"));
  CHECK(contains(help.stdout_data, "override MuMu instance"));
  CHECK(contains(help.stdout_data, "--dry-run"));

  auto top_help = sb.run({"--help"});
  CHECK(top_help.exit_code == 0);
  CHECK(contains(top_help.stdout_data, "harvest-worker"));
  CHECK(contains(top_help.stdout_data, "harvest-pick"));

  auto bad_opt = sb.run({"harvest-worker", "--nope"});
  CHECK(bad_opt.exit_code == 2);
  CHECK(contains(bad_opt.stderr_data, "unrecognized arguments: --nope"));
  CHECK(contains(bad_opt.stderr_data, "usage: hail-hydra harvest-worker"));

  auto bad_int = sb.run({"harvest-worker", "--instance", "abc"});
  CHECK(bad_int.exit_code == 2);
  CHECK(contains(bad_int.stderr_data, "argument --instance: invalid int value: 'abc'"));

  auto missing_val = sb.run({"harvest-worker", "--item"});
  CHECK(missing_val.exit_code == 2);
  CHECK(contains(missing_val.stderr_data, "argument --item: expected one argument"));

  auto flag_value = sb.run({"harvest-worker", "--dry-run=yes"});
  CHECK(flag_value.exit_code == 2);
  CHECK(contains(flag_value.stderr_data, "ignored explicit argument"));
}

TEST_CASE("Harvest CLI: harvest-worker dry-run validates and exits without IPC side effects") {
  HarvestCliSandbox sb;
  HarvestConfig cfg;
  cfg.selected_item = "collect/herb_01";
  sb.write_harvest_config(sb.harvest_dir(), cfg);
  sb.create_required_templates(sb.harvest_dir());

  auto ok = sb.run({"harvest-worker", "--dry-run"});
  CHECK(ok.exit_code == 0);
  CHECK(contains(ok.stdout_data, "dry-run ผ่าน: รวบรวม · สมุนไพร #1 (instance=1, templates="));
  CHECK_FALSE(fs::exists(sb.harvest_dir() / "status.json"));
  CHECK_FALSE(fs::exists(sb.harvest_dir() / "worker.pid"));
  CHECK_FALSE(fs::exists(sb.harvest_dir() / "stop.flag"));

  bool found_log = false;
  for (const auto& entry : fs::directory_iterator(sb.root / "logs")) {
    if (entry.path().filename().wstring().rfind(L"harvest_", 0) == 0 &&
        entry.path().extension() == L".log") {
      found_log = true;
      CHECK(contains(read_text_file(entry.path()), "เขียน log harvest ที่"));
      CHECK(contains(read_text_file(entry.path()), "dry-run ผ่าน"));
    }
  }
  CHECK(found_log);

  auto bad_item = sb.run({"harvest-worker", "--dry-run", "--item", "bad/item"});
  CHECK(bad_item.exit_code == 2);
  CHECK(contains(bad_item.stdout_data + bad_item.stderr_data, "config ไม่ถูกต้อง"));
  CHECK_FALSE(fs::exists(sb.harvest_dir() / "status.json"));

  auto bad_tpl =
      sb.run({"harvest-worker", "--dry-run", "--item", "mining/ore_01", "--instance", "4"});
  CHECK(bad_tpl.exit_code == 2);
  CHECK(contains(bad_tpl.stdout_data + bad_tpl.stderr_data,
                 "ไม่พบ template ที่จำเป็น: items/mining/ore_01, nav/start_mining"));

  // --config PATH uses PATH's parent directory; it ignores the file name and
  // always reads <parent>/config.json (worker.py quirk).
  const fs::path other = sb.tmp.path / "other";
  sb.write_harvest_config(other, cfg);
  sb.create_required_templates(other);
  auto custom = sb.run(
      {"harvest-worker", "--dry-run", "--config", path_to_utf8(other / "ignored-name.json")});
  CHECK(custom.exit_code == 0);
  CHECK_FALSE(fs::exists(other / "status.json"));
  CHECK_FALSE(fs::exists(sb.harvest_dir() / "status.json"));
}

TEST_CASE("Harvest CLI: harvest-worker validation errors write status.json with exit 2") {
  HarvestCliSandbox sb;
  HarvestConfig cfg;
  cfg.selected_item = "collect/herb_01";
  sb.write_harvest_config(sb.harvest_dir(), cfg);
  sb.create_required_templates(sb.harvest_dir());

  // Invalid item (non dry-run) -> status.json error, no pid.
  auto bad = sb.run({"harvest-worker", "--item", "bad/item"});
  CHECK(bad.exit_code == 2);
  auto st = read_status(sb.harvest_dir() / "status.json");
  REQUIRE(st.has_value());
  CHECK((*st)["state"] == "error");
  CHECK((*st)["error"] == "ยังไม่ได้เลือกไอเทมในแท็บ Harvest");
  CHECK((*st)["selected_item"].is_null());
  CHECK_FALSE(fs::exists(sb.harvest_dir() / "worker.pid"));

  // Missing templates -> status error with selected item/instance override.
  fs::remove(sb.harvest_dir() / "status.json");
  auto missing =
      sb.run({"harvest-worker", "--item", "mining/ore_01", "--instance", "4"});
  CHECK(missing.exit_code == 2);
  st = read_status(sb.harvest_dir() / "status.json");
  REQUIRE(st.has_value());
  CHECK((*st)["state"] == "error");
  CHECK((*st)["selected_item"] == "mining/ore_01");
  CHECK((*st)["instance"] == 4);
  CHECK((*st)["message"] ==
        "ไม่พบ template ที่จำเป็น: items/mining/ore_01, nav/start_mining");
  CHECK_FALSE(fs::exists(sb.harvest_dir() / "worker.pid"));

  // --config PATH parent directory receives status.json.
  const fs::path other = sb.tmp.path / "other";
  sb.write_harvest_config(other, cfg);
  fs::remove(sb.harvest_dir() / "status.json");
  auto other_missing = sb.run(
      {"harvest-worker", "--config", path_to_utf8(other / "config.json"), "--item", "mining/ore_01"});
  CHECK(other_missing.exit_code == 2);
  CHECK(fs::exists(other / "status.json"));
  CHECK_FALSE(fs::exists(sb.harvest_dir() / "status.json"));
}

TEST_CASE("Harvest CLI: harvest-worker exits 3 when worker.pid points at a live process") {
  HarvestCliSandbox sb;
  const fs::path dir = sb.tmp.path / "cfg";
  HarvestConfig cfg;
  cfg.selected_item = "collect/herb_01";
  sb.write_harvest_config(dir, cfg);
  sb.create_required_templates(dir);

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  std::wstring cmd = L"ping.exe -n 10 127.0.0.1";
  const BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                                 nullptr, nullptr, &si, &pi);
  REQUIRE(ok != 0);
  write_pid(dir / "worker.pid", static_cast<int>(pi.dwProcessId));

  auto res = sb.run({"harvest-worker", "--config", path_to_utf8(dir / "config.json")});
  CHECK(res.exit_code == 3);
  CHECK(contains(res.stdout_data, "มี harvest worker รันอยู่แล้ว (pid " +
                                      std::to_string(pi.dwProcessId) + ")"));
  CHECK_FALSE(fs::exists(dir / "status.json"));
  CHECK(read_pid(dir / "worker.pid") == static_cast<int>(pi.dwProcessId));

  TerminateProcess(pi.hProcess, 1);
  WaitForSingleObject(pi.hProcess, 5000);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
}

TEST_CASE("Harvest CLI: harvest-pick crops from --source and saves under modes/harvest/templates") {
  HarvestCliSandbox sb;
  const std::string source = fixture_screen("evcap_5_08.png");

  auto help = sb.run({"harvest-pick", "--help"});
  CHECK(help.exit_code == 0);
  CHECK(contains(help.stdout_data, "usage: hail-hydra harvest-pick"));
  CHECK(contains(help.stdout_data, "--roi"));

  auto ok = sb.run({"harvest-pick", "nav/custom", "--source", source, "--roi", "10,20,30,40"});
  CHECK(ok.exit_code == 0);
  CHECK(contains(ok.stdout_data,
                 "บันทึก harvest template 'custom.png' ขนาด 30x40 -> "));
  CHECK(contains(ok.stdout_data, "จุดคลิกกลางโดยประมาณ (25, 40) ของภาพต้นทาง"));
  const fs::path out = sb.harvest_dir() / "templates" / "nav" / "custom.png";
  REQUIRE(fs::exists(out));
  const auto img = imread_unicode(out, 1);
  REQUIRE(img.has_value());
  CHECK(img->cols == 30);
  CHECK(img->rows == 40);
  CHECK_FALSE(fs::exists(sb.root / "templates" / "nav" / "custom.png"));

  // Extension is kept when supplied; float text accepted like Python int(float(p)).
  auto with_ext = sb.run({"harvest-pick", "nav/other.jpg", "--source", source, "--roi", "0 0 20.9 15"});
  CHECK(with_ext.exit_code == 0);
  CHECK(fs::exists(sb.harvest_dir() / "templates" / "nav" / "other.jpg"));

  auto bad_source = sb.run({"harvest-pick", "x", "--source", path_to_utf8(sb.root / "nope.png"),
                            "--roi", "0 0 10 10"});
  CHECK(bad_source.exit_code == 1);
  CHECK(contains(bad_source.stdout_data, "อ่านภาพไม่ได้"));

  auto bad_roi = sb.run({"harvest-pick", "x", "--source", source, "--roi", "1 2 3"});
  CHECK(bad_roi.exit_code == 1);
  CHECK(contains(bad_roi.stderr_data + bad_roi.stdout_data, "--roi ต้องเป็น x y w h"));

  auto tiny = sb.run({"harvest-pick", "tiny", "--source", source, "--roi", "0 0 2 10"});
  CHECK(tiny.exit_code == 1);
  CHECK(contains(tiny.stdout_data, "ไม่ได้เลือกกรอบ"));
  CHECK_FALSE(fs::exists(sb.harvest_dir() / "templates" / "tiny.png"));

  auto no_roi = sb.run({"harvest-pick", "no_roi", "--source", source}, 10.0);
  CHECK_FALSE(no_roi.timed_out);
  CHECK(no_roi.exit_code == 1);
  CHECK(contains(no_roi.stderr_data + no_roi.stdout_data, "--roi"));
}
