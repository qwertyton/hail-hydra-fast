#include <doctest/doctest.h>

#include "core/imgio.h"
#include "core/json_util.h"
#include "core/utf8.h"
#include "test_utils.h"
#include "vision/vision.h"

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace hail_hydra;

namespace {

// OpenCV 4.14 (vcpkg) vs cv2 5.0 (Python reference) can differ by slightly more
// than 1e-4 on low-score gray matches.
constexpr double kScoreTolerance = 2e-4;

fs::path fixture_templates() { return testutil::fixtures_dir() / "templates"; }
fs::path fixture_screenshots() { return testutil::fixtures_dir() / "screenshots"; }

const cv::Mat& load_screen(std::map<std::string, cv::Mat>& cache, const std::string& name) {
  auto it = cache.find(name);
  if (it != cache.end()) return it->second;
  auto img = imread_unicode(fixture_screenshots() / path_from_utf8(name), cv::IMREAD_COLOR);
  REQUIRE(img.has_value());
  auto [inserted, ok] = cache.emplace(name, std::move(*img));
  REQUIRE(ok);
  return inserted->second;
}

}  // namespace

TEST_CASE("Vision template metadata matches golden (sidecars, modes, masks, offsets)") {
  const auto golden_path = testutil::golden_dir() / "vision_golden.json";
  const std::string text = read_text_file(golden_path);
  const Json golden = Json::parse(text);
  const double global_thr = golden["meta"]["global_threshold"].get<double>();

  Vision vision(fixture_templates(), global_thr);
  for (auto it = golden["templates"].begin(); it != golden["templates"].end(); ++it) {
    const std::string name = it.key();
    const Json& exp = it.value();
    CAPTURE(name);
    bool loaded = false;
    try {
      const TemplateInfo& info = vision.load(name);
      loaded = true;
      CHECK(info.w == exp["w"].get<int>());
      CHECK(info.h == exp["h"].get<int>());
      CHECK(info.mode == exp["mode"].get<std::string>());
      CHECK(info.gray == exp["gray"].get<bool>());
      CHECK(!info.mask.empty() == exp["has_mask"].get<bool>());
      CHECK(info.has_alpha == exp["has_alpha"].get<bool>());
      if (exp["threshold"].is_null()) {
        CHECK_FALSE(info.threshold.has_value());
      } else {
        REQUIRE(info.threshold.has_value());
        CHECK(*info.threshold == doctest::Approx(exp["threshold"].get<double>()));
      }
      if (exp["region"].is_null()) {
        CHECK_FALSE(info.region.has_value());
      } else {
        REQUIRE(info.region.has_value());
        for (int i = 0; i < 4; ++i) {
          CHECK((*info.region)[i] == exp["region"][i].get<int>());
        }
      }
      if (exp["click_offset"].is_null()) {
        CHECK_FALSE(info.click_offset.has_value());
      } else {
        REQUIRE(info.click_offset.has_value());
        CHECK(info.click_offset->first == exp["click_offset"][0].get<int>());
        CHECK(info.click_offset->second == exp["click_offset"][1].get<int>());
      }
      CHECK(info.mask_min == exp["mask_min"].get<int>());
      CHECK(info.mask_spread == exp["mask_spread"].get<int>());
      CHECK(vision.threshold_for(name) == doctest::Approx(exp["threshold_for"].get<double>()));
    } catch (const std::exception& e) {
      if (loaded) throw;
      FAIL("load failed: " << e.what());
    }
  }
}

TEST_CASE("Vision find() matches Python golden results") {
  const auto golden_path = testutil::golden_dir() / "vision_golden.json";
  const Json golden = Json::parse(read_text_file(golden_path));
  Vision vision(fixture_templates(), golden["meta"]["global_threshold"].get<double>());
  std::map<std::string, cv::Mat> screens;
  for (const auto& c : golden["find_cases"]) {
    const std::string id = c["id"].get<std::string>();
    CAPTURE(id);
    const cv::Mat& img = load_screen(screens, c["image"].get<std::string>());
    std::optional<double> thr;
    if (!c["threshold"].is_null()) thr = c["threshold"].get<double>();
    std::optional<Vision::Region> region;
    if (!c["region"].is_null()) {
      region = Vision::Region{c["region"][0].get<int>(), c["region"][1].get<int>(),
                              c["region"][2].get<int>(), c["region"][3].get<int>()};
    }
    const auto got = vision.find(img, c["template"].get<std::string>(), thr, region);
    const Json& exp = c["expected"];
    if (exp.is_null()) {
      CHECK_FALSE(got.has_value());
    } else {
      REQUIRE(got.has_value());
      CHECK(got->name == exp["name"].get<std::string>());
      INFO("cpp score=" << got->score << " python score=" << exp["score"].get<double>());
      CHECK(std::abs(got->score - exp["score"].get<double>()) <= kScoreTolerance);
      CHECK(got->x == exp["x"].get<int>());
      CHECK(got->y == exp["y"].get<int>());
      CHECK(got->w == exp["w"].get<int>());
      CHECK(got->h == exp["h"].get<int>());
    }
  }
}

TEST_CASE("Vision find_all() matches Python golden results (ordering, overlap, limit)") {
  const auto golden_path = testutil::golden_dir() / "vision_golden.json";
  const Json golden = Json::parse(read_text_file(golden_path));
  Vision vision(fixture_templates(), golden["meta"]["global_threshold"].get<double>());
  std::map<std::string, cv::Mat> screens;
  for (const auto& c : golden["find_all_cases"]) {
    const std::string id = c["id"].get<std::string>();
    CAPTURE(id);
    const cv::Mat& img = load_screen(screens, c["image"].get<std::string>());
    std::optional<double> thr;
    if (!c["threshold"].is_null()) thr = c["threshold"].get<double>();
    std::optional<Vision::Region> region;
    if (!c["region"].is_null()) {
      region = Vision::Region{c["region"][0].get<int>(), c["region"][1].get<int>(),
                              c["region"][2].get<int>(), c["region"][3].get<int>()};
    }
    const auto got = vision.find_all(img, c["template"].get<std::string>(), thr, region,
                                     c["limit"].get<int>(), c["overlap"].get<double>());
    const Json& exp = c["expected"];
    REQUIRE(got.size() == exp.size());
    for (size_t i = 0; i < got.size(); ++i) {
      CAPTURE(i);
      CHECK(got[i].name == exp[i]["name"].get<std::string>());
      CHECK(std::abs(got[i].score - exp[i]["score"].get<double>()) <= kScoreTolerance);
      CHECK(got[i].x == exp[i]["x"].get<int>());
      CHECK(got[i].y == exp[i]["y"].get<int>());
      CHECK(got[i].w == exp[i]["w"].get<int>());
      CHECK(got[i].h == exp[i]["h"].get<int>());
    }
  }
}

TEST_CASE("Vision resolve, exists, template_names and click_offset") {
  Vision vision(fixture_templates(), 0.82);
  CHECK(vision.exists("menu_open_btn"));
  CHECK_FALSE(vision.exists("does_not_exist"));
  const auto names = vision.template_names();
  std::vector<std::string> sorted = names;
  std::sort(sorted.begin(), sorted.end());
  CHECK(names == sorted);
  CHECK(names.size() == 8);
  CHECK(vision.resolve("menu_open_btn.png").has_value());
  CHECK(vision.resolve("menu_open_btn")->extension() == ".png");

  // Direct path takes priority over templates dir.
  testutil::TempDir tmp;
  const auto standalone = tmp.path / "menu_open_btn.png";
  fs::copy_file(fixture_templates() / "menu_open_btn.png", standalone);
  CHECK(vision.resolve(path_to_utf8(standalone)) == standalone);

  const auto offset = vision.click_offset("interact_pill");
  REQUIRE(offset.has_value());
  CHECK(offset->first == 105);
  CHECK(offset->second == 30);
  CHECK_FALSE(vision.click_offset("menu_open_btn").has_value());
}

TEST_CASE("Vision errors: missing template, non-RGBA white_text, bad sidecar resets defaults") {
  testutil::TempDir tmp;
  const auto tpl_dir = tmp.path / "templates";
  fs::create_directories(tpl_dir);

  Vision vision(tpl_dir, 0.82);
  CHECK_THROWS_WITH_AS(vision.load("nope"), doctest::Contains("ไม่พบ template 'nope'"), std::runtime_error);
  cv::Mat screen(50, 50, CV_8UC3, cv::Scalar(0, 0, 0));
  CHECK_THROWS_AS(vision.find(screen, "nope"), std::runtime_error);

  // RGB template with mode white_text -> error
  cv::Mat rgb(10, 10, CV_8UC3, cv::Scalar(255, 255, 255));
  imwrite_unicode(tpl_dir / "bad_wt.png", rgb);
  {
    std::ofstream out(tpl_dir / "bad_wt.json");
    out << R"({"mode": "white_text"})";
  }
  CHECK_THROWS_WITH_AS(vision.load("bad_wt"), doctest::Contains("ต้องเป็น PNG แบบ RGBA"),
                       std::runtime_error);

  // Corrupt sidecar -> all defaults (not half-applied)
  cv::Mat gray(10, 10, CV_8UC3, cv::Scalar(10, 10, 10));
  imwrite_unicode(tpl_dir / "corrupt_sidecar.png", gray);
  {
    std::ofstream out(tpl_dir / "corrupt_sidecar.json");
    out << R"({"mode": "white_text", "threshold": 0.5, "region": [1,2,3,4], "gray": true, "mask_min": 10, "oops": })";
  }
  const TemplateInfo& info = vision.load("corrupt_sidecar");
  CHECK(info.mode == "rgb");
  CHECK_FALSE(info.threshold.has_value());
  CHECK_FALSE(info.region.has_value());
  CHECK_FALSE(info.gray);
  CHECK(info.mask_min == 180);
  CHECK(info.mask_spread == 40);

  // Bad value inside otherwise valid sidecar also resets everything
  imwrite_unicode(tpl_dir / "bad_value.png", gray);
  {
    std::ofstream out(tpl_dir / "bad_value.json");
    out << R"({"mode": "white_text", "region": [1,2,3,4], "threshold": "abc"})";
  }
  const TemplateInfo& info2 = vision.load("bad_value");
  CHECK(info2.mode == "rgb");
  CHECK_FALSE(info2.region.has_value());
  CHECK_FALSE(info2.threshold.has_value());
}

TEST_CASE("Vision alpha mask and gray template handling") {
  // Gray template: mask is released, image is single channel.
  testutil::TempDir tmp;
  const auto tpl_dir = tmp.path / "templates";
  fs::create_directories(tpl_dir);
  cv::Mat bgr(8, 8, CV_8UC3, cv::Scalar(10, 20, 30));
  imwrite_unicode(tpl_dir / "g.png", bgr);
  {
    std::ofstream out(tpl_dir / "g.json");
    out << R"({"gray": true, "region": [0,0,100,100]})";
  }
  // Alpha template with transparent pixels -> mask from alpha
  cv::Mat bgra(8, 8, CV_8UC4, cv::Scalar(10, 20, 30, 255));
  bgra.at<cv::Vec4b>(0, 0)[3] = 0;
  imwrite_unicode(tpl_dir / "a.png", bgra);
  {
    std::ofstream out(tpl_dir / "a.json");
    out << R"({"region": [0,0,100,100]})";
  }
  Vision vision(tpl_dir, 0.82);
  const TemplateInfo& g = vision.load("g");
  CHECK(g.gray);
  CHECK(g.mask.empty());
  CHECK(g.img.channels() == 1);
  const TemplateInfo& a = vision.load("a");
  CHECK_FALSE(a.mask.empty());
  CHECK(a.img.channels() == 3);
  CHECK(a.mask.at<uchar>(0, 0) == 0);
  CHECK(a.mask.at<uchar>(1, 1) == 255);

  // white_mask exact pixel condition
  cv::Mat px(1, 4, CV_8UC3);
  px.at<cv::Vec3b>(0, 0) = cv::Vec3b(200, 200, 200);  // white -> 255
  px.at<cv::Vec3b>(0, 1) = cv::Vec3b(180, 180, 180);  // 180 not > 180 -> 0
  px.at<cv::Vec3b>(0, 2) = cv::Vec3b(250, 200, 200);  // spread 50 >= 40 -> 0
  px.at<cv::Vec3b>(0, 3) = cv::Vec3b(221, 220, 219);  // spread 2 < 40 -> 255
  const cv::Mat mask = Vision::white_mask(px, 180, 40);
  CHECK(mask.at<uchar>(0, 0) == 255);
  CHECK(mask.at<uchar>(0, 1) == 0);
  CHECK(mask.at<uchar>(0, 2) == 0);
  CHECK(mask.at<uchar>(0, 3) == 255);
}

TEST_CASE("Vision region edge cases do not throw") {
  Vision vision(fixture_templates(), 0.82);
  const auto img = imread_unicode(fixture_screenshots() / "evcap_5_08.png", cv::IMREAD_COLOR);
  REQUIRE(img.has_value());
  // Region completely outside the screen -> no match, no throw.
  CHECK_FALSE(vision.find(*img, "menu_open_btn", std::nullopt, Vision::Region{5000, 5000, 6000, 6000})
                  .has_value());
  // Region smaller than template -> no match, no throw.
  CHECK_FALSE(vision.find(*img, "attack_btn", std::nullopt, Vision::Region{0, 0, 10, 10}).has_value());
  // Region clamped to screen edges still finds.
  const auto m = vision.find(*img, "attack_btn", std::nullopt, Vision::Region{-50, -50, 99999, 99999});
  REQUIRE(m.has_value());
  CHECK(m->x == 1080);
  CHECK(m->y == 790);
  // Corrupt screen (empty Mat) -> no throw, no match.
  cv::Mat empty;
  CHECK_FALSE(vision.find(empty, "menu_open_btn").has_value());
  CHECK(vision.find_all(empty, "menu_open_btn").empty());
}

TEST_CASE("Vision annotate draws green box and label") {
  Vision vision(fixture_templates(), 0.82);
  const auto img = imread_unicode(fixture_screenshots() / "evcap_5_08.png", cv::IMREAD_COLOR);
  REQUIRE(img.has_value());
  const auto m = vision.find(*img, "attack_btn");
  REQUIRE(m.has_value());
  const cv::Mat annotated = Vision::annotate(*img, {*m});
  CHECK(annotated.size() == img->size());
  CHECK(annotated.type() == img->type());
  // Top border pixel is the green rectangle color (0, 220, 0).
  CHECK(annotated.at<cv::Vec3b>(m->y, m->x + 10) == cv::Vec3b(0, 220, 0));
  // Image outside box is unchanged.
  CHECK(annotated.at<cv::Vec3b>(10, 10) == img->at<cv::Vec3b>(10, 10));
}

TEST_CASE("Vision find_scaled resizes template before matching") {
  testutil::TempDir tmp;
  cv::Mat tpl(100, 100, CV_8UC3);
  cv::randu(tpl, cv::Scalar(0, 0, 0), cv::Scalar(255, 255, 255));
  REQUIRE(cv::imwrite((tmp.path / "scaled_tpl.png").string(), tpl));

  cv::Mat scaled;
  cv::resize(tpl, scaled, cv::Size(88, 88), 0.0, 0.0, cv::INTER_AREA);
  cv::Mat screen(300, 400, CV_8UC3, cv::Scalar(32, 32, 32));
  scaled.copyTo(screen(cv::Rect(120, 90, 88, 88)));

  Vision vision(tmp.path, 0.82);
  const auto m = vision.find_scaled(screen, "scaled_tpl", 0.88, 0.8,
                                    Vision::Region{50, 50, 300, 250});
  REQUIRE(m.has_value());
  CHECK(m->score > 0.99);
  CHECK(m->x == 120);
  CHECK(m->y == 90);
  CHECK(m->w == 88);
  CHECK(m->h == 88);
}

TEST_CASE("Vision wait_for polls grab until match or timeout") {
  Vision vision(fixture_templates(), 0.82);
  const auto img = imread_unicode(fixture_screenshots() / "evcap_5_08.png", cv::IMREAD_COLOR);
  REQUIRE(img.has_value());
  cv::Mat blank(img->rows, img->cols, CV_8UC3, cv::Scalar(0, 0, 0));
  int calls = 0;
  auto [m, last] = vision.wait_for(
      [&]() -> cv::Mat {
        ++calls;
        return calls >= 2 ? *img : blank;
      },
      "menu_open_btn", 2.0, 0.01, 0.5);
  REQUIRE(m.has_value());
  CHECK(calls == 2);
  CHECK(m->x == 1522);

  calls = 0;
  auto [m2, last2] = vision.wait_for(
      [&]() -> cv::Mat {
        ++calls;
        return blank;
      },
      "menu_open_btn", 0.05, 0.01, 0.5);
  CHECK_FALSE(m2.has_value());
  CHECK(calls >= 1);
}
