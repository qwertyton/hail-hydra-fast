#include <doctest/doctest.h>

#include "core/imgio.h"
#include "core/utf8.h"
#include "ocr/ocr.h"
#include "test_utils.h"

#include <opencv2/imgcodecs.hpp>

#include <filesystem>
#include <string>

namespace fs = std::filesystem;
using namespace hail_hydra;

namespace {

fs::path ocr_script_path() {
#ifdef HAIL_HYDRA_DIST_DIR
  return fs::path(HAIL_HYDRA_DIST_DIR) / "bot" / "ocr.ps1";
#else
  return fs::current_path() / "dist" / "bot" / "ocr.ps1";
#endif
}

}  // namespace

TEST_CASE("normalize_text keeps only lowercase a-z0-9") {
  CHECK(normalize_text("Stormy Knight!") == "stormyknight");
  CHECK(normalize_text("  Prontera 2 - SEA #1 ") == "prontera2sea1");
  CHECK(normalize_text("") == "");
  CHECK(normalize_text("ABCxyz019") == "abcxyz019");
  CHECK(normalize_text("\xe0\xb8\xaa\xe0\xb8\xa7\xe0\xb8\xb1\xe0\xb8\xaa\xe0\xb8\x94\xe0\xb8\xb5") == "");
  CHECK(ocr_normalize_text("Morroc") == "morroc");
}

TEST_CASE("OcrEngine PowerShell backend matches legacy ocr.ps1 output") {
  REQUIRE(fs::exists(ocr_script_path()));
  const auto img = imread_unicode(testutil::fixtures_dir() / "screenshots" / "login_state.png",
                                  cv::IMREAD_COLOR);
  REQUIRE(img.has_value());
  OcrEngine engine("powershell", ocr_script_path());
  const auto lines = engine.recognize(*img, 20.0);
  INFO("last_error=" << engine.last_error());
  REQUIRE_FALSE(lines.empty());
  CHECK(lines.size() == 5);
  CHECK(lines[0].text == "Magrwm Break");
  CHECK(lines[0].x == 718);
  CHECK(lines[0].y == 298);
  CHECK(lines[0].w == 96);
  CHECK(lines[0].h == 14);
  CHECK(lines[1].text == "Demonbane");
  CHECK(lines[1].x == 718);
  CHECK(lines[1].y == 336);
  CHECK(engine.last_error().empty());

  // Empty image -> no lines, no error.
  cv::Mat empty;
  CHECK(engine.recognize(empty).empty());
}

TEST_CASE("OcrEngine WinRT backend agrees with PowerShell backend") {
  REQUIRE(fs::exists(ocr_script_path()));
  const auto img = imread_unicode(testutil::fixtures_dir() / "screenshots" / "login_state.png",
                                  cv::IMREAD_COLOR);
  REQUIRE(img.has_value());
  OcrEngine rt("winrt", ocr_script_path());
  const auto rt_lines = rt.recognize_winrt(*img);
  INFO("winrt error=" << rt.last_error());
  if (rt_lines.empty()) {
    MESSAGE("WinRT OCR unavailable on this machine (will fall back to PowerShell): "
            << rt.last_error());
    return;
  }
  OcrEngine ps("powershell", ocr_script_path());
  const auto ps_lines = ps.recognize_powershell(*img, 20.0);
  REQUIRE(rt_lines.size() == ps_lines.size());
  for (size_t i = 0; i < rt_lines.size(); ++i) {
    CAPTURE(i);
    CHECK(rt_lines[i].text == ps_lines[i].text);
    CHECK(rt_lines[i].x == ps_lines[i].x);
    CHECK(rt_lines[i].y == ps_lines[i].y);
    CHECK(rt_lines[i].w == ps_lines[i].w);
    CHECK(rt_lines[i].h == ps_lines[i].h);
  }
  // Fallback-capable "auto" path returns the same lines.
  OcrEngine auto_engine("auto", ocr_script_path());
  const auto auto_lines = auto_engine.recognize(*img, 20.0);
  CHECK(auto_lines.size() == rt_lines.size());
}
