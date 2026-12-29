#include <doctest/doctest.h>

#include "core/accounts.h"
#include "core/config.h"
#include "core/imgio.h"
#include "core/state.h"
#include "core/utf8.h"
#include "device/win_process.h"
#include "test_utils.h"

#include <opencv2/imgcodecs.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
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

struct CliSandbox {
  testutil::TempDir tmp;
  fs::path root;

  CliSandbox() {
    root = tmp.path / "app";
    fs::create_directories(root / "templates");
    fs::create_directories(root / "screenshots");
    REQUIRE(fs::exists(dist_exe()));
    fs::copy_file(dist_exe(), root / "hail-hydra.exe");
    Config cfg;
    cfg.save(root / "config.json");
    const auto fixtures = testutil::fixtures_dir();
    for (const char* tpl :
         {"attack_btn", "quest_track_on", "popup_close", "menu_open_btn", "auto_label_on"}) {
      for (const char* ext : {".png", ".json"}) {
        const fs::path src = fixtures / "templates" / (std::string(tpl) + ext);
        if (fs::exists(src)) fs::copy_file(src, root / "templates" / (std::string(tpl) + ext));
      }
    }
  }

  ProcessResult run(const std::vector<std::string>& args, double timeout_sec = 60.0) {
    return run_process(root / "hail-hydra.exe", args, timeout_sec);
  }
};

std::string fixture_screen(const char* name) {
  return path_to_utf8(testutil::fixtures_dir() / "screenshots" / name);
}

bool contains(const std::string& haystack, const std::string& needle) {
  return haystack.find(needle) != std::string::npos;
}

}  // namespace

TEST_CASE("CLI: help and usage errors") {
  CliSandbox sb;
  auto help = sb.run({"--help"});
  CHECK(help.exit_code == 0);
  CHECK(contains(help.stdout_data, "usage: hail-hydra"));
  CHECK(contains(help.stdout_data, "harvest-worker"));

  auto find_help = sb.run({"find", "--help"});
  CHECK(find_help.exit_code == 0);
  CHECK(contains(find_help.stdout_data, "usage: hail-hydra find"));

  auto run_help = sb.run({"run", "--help"});
  CHECK(run_help.exit_code == 0);
  CHECK(contains(run_help.stdout_data, "usage: hail-hydra run"));
  CHECK(contains(run_help.stdout_data, "--task TASK"));
  CHECK(contains(run_help.stdout_data, "--cycles CYCLES"));
  CHECK_FALSE(contains(run_help.stdout_data, "farm"));

  // farm mode was removed: rejected as a usage error before touching any device.
  auto farm_task = sb.run({"run", "--task", "farm"});
  CHECK(farm_task.exit_code == 2);
  CHECK(contains(farm_task.stderr_data, "invalid choice"));
  CHECK(contains(farm_task.stderr_data, "quest"));

  auto switch_help = sb.run({"switch", "--help"});
  CHECK(switch_help.exit_code == 0);
  CHECK(contains(switch_help.stdout_data, "usage: hail-hydra switch"));
  CHECK(contains(switch_help.stdout_data, "--index INDEX"));
  CHECK(contains(switch_help.stdout_data, "--cycles CYCLES"));

  auto bad_run_cycles = sb.run({"run", "--cycles", "abc"});
  CHECK(bad_run_cycles.exit_code == 2);
  auto bad_switch_index = sb.run({"switch", "--index", "abc"});
  CHECK(bad_switch_index.exit_code == 2);

  auto no_args = sb.run({});
  CHECK(no_args.exit_code == 2);

  auto bad_cmd = sb.run({"bogus"});
  CHECK(bad_cmd.exit_code == 2);
  CHECK(contains(bad_cmd.stderr_data, "invalid choice"));

  auto bad_opt = sb.run({"clean", "--nope"});
  CHECK(bad_opt.exit_code == 2);

  auto missing_pos = sb.run({"tap", "1"});
  CHECK(missing_pos.exit_code == 2);

  auto bad_int = sb.run({"tap", "abc", "2"});
  CHECK(bad_int.exit_code == 2);
}

TEST_CASE("CLI: accounts, state and reset-state") {
  CliSandbox sb;
  Config cfg;
  cfg.save(sb.root / "config.json");

  // Missing accounts file -> exit 1 with Thai error.
  auto missing = sb.run({"accounts"});
  CHECK(missing.exit_code == 1);
  CHECK(contains(missing.stderr_data, "ไม่พบไฟล์บัญชี"));

  save_accounts({Account{"main@example.com", "main@example.com", "secret1", "primary"},
                 Account{"alt", "alt_id", "pw2", ""}},
                sb.root / "accounts.txt");
  auto acc = sb.run({"accounts"});
  CHECK(acc.exit_code == 0);
  CHECK(contains(acc.stdout_data, "ไฟล์บัญชี: accounts.txt (2 บัญชี)"));
  CHECK(contains(acc.stdout_data, "1. main@example.com         id=main@example.com  pass=s*****1  note=primary"));
  CHECK(contains(acc.stdout_data, "2. alt_id "));
  CHECK(contains(acc.stdout_data, "id=alt_id  pass=p*2"));
  CHECK(contains(acc.stdout_data, "plaintext"));

  // Default state output (no state.json yet)
  auto st0 = sb.run({"state"});
  CHECK(st0.exit_code == 0);
  CHECK(contains(st0.stdout_data, "ยังไม่มีไฟล์ state"));
  CHECK(contains(st0.stdout_data, "  current_index: -1"));
  CHECK(contains(st0.stdout_data, "  done_ids: []"));
  CHECK(contains(st0.stdout_data, "  switch_phase: None"));

  update_state(Json::object({{"current_index", 1},
                             {"current_id", "bob"},
                             {"done_ids", Json::array({"alice"})},
                             {"switch_phase", "goto_login"}}),
               sb.root / "state.json");
  auto st1 = sb.run({"state"});
  CHECK(st1.exit_code == 0);
  CHECK(contains(st1.stdout_data, "ไฟล์ state:"));
  CHECK(contains(st1.stdout_data, "  current_index: 1"));
  CHECK(contains(st1.stdout_data, "  current_id: bob"));
  CHECK(contains(st1.stdout_data, "  done_ids: ['alice']"));
  CHECK(contains(st1.stdout_data, "  switch_phase: goto_login"));

  auto rst = sb.run({"reset-state"});
  CHECK(rst.exit_code == 0);
  CHECK(contains(rst.stdout_data, "รีเซ็ต state แล้ว"));
  CHECK_FALSE(fs::exists(sb.root / "state.json"));
  auto rst2 = sb.run({"reset-state"});
  CHECK(rst2.exit_code == 0);
  CHECK(contains(rst2.stdout_data, "ไม่มีไฟล์ state อยู่แล้ว"));
}

TEST_CASE("CLI: pick --roi saves cropped template and validates input") {
  CliSandbox sb;
  const std::string source = fixture_screen("evcap_5_08.png");
  auto ok = sb.run({"pick", "new_tpl", "--source", source, "--roi", "1070,780,90,90"});
  CHECK(ok.exit_code == 0);
  CHECK(contains(ok.stdout_data, "บันทึก template 'new_tpl.png' ขนาด 90x90"));
  CHECK(contains(ok.stdout_data, "x=1070 y=780 กึ่งกลาง (1115, 825)"));
  const auto saved = imread_unicode(sb.root / "templates" / "new_tpl.png", cv::IMREAD_UNCHANGED);
  REQUIRE(saved.has_value());
  CHECK(saved->cols == 90);
  CHECK(saved->rows == 90);

  // Explicit extension is kept.
  auto with_ext = sb.run({"pick", "other.jpg", "--source", source, "--roi", "0 0 20 20"});
  CHECK(with_ext.exit_code == 0);
  CHECK(fs::exists(sb.root / "templates" / "other.jpg"));

  // Clamped to image bounds.
  auto clamped = sb.run({"pick", "edge", "--source", source, "--roi", "1590,890,100,100"});
  CHECK(clamped.exit_code == 0);
  CHECK(contains(clamped.stdout_data, "ขนาด 10x10"));
  CHECK(contains(clamped.stdout_data, "x=1590 y=890"));

  // w <= 2 or h <= 2 -> cancelled, exit 1
  auto tiny = sb.run({"pick", "tiny", "--source", source, "--roi", "0,0,2,10"});
  CHECK(tiny.exit_code == 1);
  CHECK(contains(tiny.stdout_data, "ยกเลิกการเลือก"));
  CHECK_FALSE(fs::exists(sb.root / "templates" / "tiny.png"));

  // Malformed --roi -> exit 1 with Thai error
  auto bad = sb.run({"pick", "bad", "--source", source, "--roi", "1,2,3"});
  CHECK(bad.exit_code == 1);
  CHECK(contains(bad.stderr_data, "--roi ต้องเป็น x y w h"));

  // Missing source image -> exit 1
  auto nosrc = sb.run({"pick", "bad", "--source", path_to_utf8(sb.root / "nope.png"), "--roi", "0 0 10 10"});
  CHECK(nosrc.exit_code == 1);
  CHECK(contains(nosrc.stderr_data, "เปิดไฟล์ภาพไม่ได้"));
}

TEST_CASE("CLI: find on --source matches reference output and writes annotation") {
  CliSandbox sb;
  const std::string source = fixture_screen("evcap_5_08.png");
  const fs::path out_path = sb.tmp.path / "annotated.png";
  auto res = sb.run({"find", "attack_btn", "--source", source, "--out", path_to_utf8(out_path)});
  CHECK(res.exit_code == 0);
  CHECK(contains(res.stdout_data, "พบ 'attack_btn' คะแนน 0.999 ที่ x=1080 y=790 ขนาด 66x66 กึ่งกลาง (1113, 823)"));
  CHECK(contains(res.stdout_data, "ภาพตรวจสอบ -> " + path_to_utf8(out_path)));
  CHECK(fs::exists(out_path));

  // Threshold too high -> no match, exit 1
  auto none = sb.run(
      {"find", "attack_btn", "--source", source, "--threshold", "0.99999", "--out", path_to_utf8(out_path)});
  CHECK(none.exit_code == 1);
  CHECK(contains(none.stdout_data, "ไม่พบ 'attack_btn' (คะแนนสูงสุด 0.999, threshold 1.00)"));

  // Missing template -> exit 1 with two lines
  auto missing = sb.run({"find", "no_such_tpl", "--source", source});
  CHECK(missing.exit_code == 1);
  CHECK(contains(missing.stdout_data, "❌ ไม่พบ template 'no_such_tpl'"));

  // --all with limit on white_text template (find_all ordering/overlap)
  const std::string live = fixture_screen("live_step_6.png");
  auto all = sb.run({"find", "quest_track_on", "--source", live, "--all", "--max", "3"});
  CHECK(all.exit_code == 0);
  size_t found_lines = 0;
  {
    std::istringstream iss(all.stdout_data);
    std::string line;
    while (std::getline(iss, line)) {
      if (line.rfind("พบ 'quest_track_on'", 0) == 0) ++found_lines;
    }
  }
  CHECK(found_lines == 3);
  CHECK(contains(all.stdout_data, "ที่ x=616 y=301"));

  // Default --out writes screenshots/debug_<stem>.png and prunes.
  auto def = sb.run({"find", "menu_open_btn", "--source", source});
  CHECK(def.exit_code == 0);
  CHECK(fs::exists(sb.root / "screenshots" / "debug_menu_open_btn.png"));

  // Region parsing error -> exit 1
  auto bad_region = sb.run({"find", "attack_btn", "--source", source, "--region", "1 2 3"});
  CHECK(bad_region.exit_code == 1);
  CHECK(contains(bad_region.stderr_data, "--region ต้องเป็น x1 y1 x2 y2"));

  // Corrupt config.json -> exit 1 with error
  {
    std::ofstream out(sb.root / "config.json", std::ios::binary | std::ios::trunc);
    out << "{not json";
  }
  auto bad_cfg = sb.run({"find", "attack_btn", "--source", source});
  CHECK(bad_cfg.exit_code == 1);
  CHECK(contains(bad_cfg.stderr_data, "config.json"));
}

TEST_CASE("CLI: clean prunes oldest screenshots by count") {
  CliSandbox sb;
  const fs::path shots = sb.root / "screenshots";
  const auto now = fs::file_time_type::clock::now();
  const char* names[5] = {"a.png", "b.png", "c.png", "d.png", "e.png"};
  for (int i = 0; i < 5; ++i) {
    const fs::path p = shots / names[i];
    std::ofstream out(p, std::ios::binary);
    out << "x";
    out.close();
    fs::last_write_time(p, now - std::chrono::hours(10 - i));
  }
  // .gitkeep must be ignored
  {
    std::ofstream out(shots / ".gitkeep", std::ios::binary);
    out << "keep";
  }
  auto res = sb.run({"clean", "--max", "2", "--days", "0"});
  CHECK(res.exit_code == 0);
  CHECK(contains(res.stdout_data, "ลบภาพเก่าใน screenshots/ แล้ว 3 ไฟล์ (เก็บไม่เกิน 2 ไฟล์ / 0 วัน)"));
  CHECK(fs::exists(shots / "d.png"));
  CHECK(fs::exists(shots / "e.png"));
  CHECK(fs::exists(shots / ".gitkeep"));
  CHECK_FALSE(fs::exists(shots / "a.png"));
  CHECK_FALSE(fs::exists(shots / "b.png"));
  CHECK_FALSE(fs::exists(shots / "c.png"));
  CHECK(contains(res.stdout_data, "(ลบไป 3 ไฟล์)"));
  CHECK(contains(res.stdout_data, "เหลือ 2 ไฟล์"));
}

TEST_CASE("CLI: pick without --roi fails cleanly in non-interactive shell") {
  CliSandbox sb;
  const std::string source = fixture_screen("evcap_5_08.png");
  auto res = sb.run({"pick", "no_roi", "--source", source}, 10.0);
  CHECK_FALSE(res.timed_out);
  CHECK(res.exit_code == 1);
  CHECK(contains(res.stderr_data, "--roi"));
}
