// Template health regression: templates used for login / character select /
// title account button must match the real UI screenshots and stay above
// their configured thresholds without matching the other screens.

#include <doctest/doctest.h>

#include "bot/constants.h"
#include "core/imgio.h"
#include "fake_bot.h"
#include "test_utils.h"
#include "vision/vision.h"

#include <opencv2/imgcodecs.hpp>

#include <filesystem>
#include <string>

using namespace hail_hydra;

namespace {

std::filesystem::path fixture_shot(const char* name) {
  return testutil::fixtures_dir() / "screenshots" / name;
}

cv::Mat load_shot(const char* name) {
  auto img = imread_unicode(fixture_shot(name), cv::IMREAD_COLOR);
  REQUIRE(img.has_value());
  return *img;
}

double best_score(Vision& vis, const cv::Mat& screen, const char* name) {
  auto m = vis.find(screen, name, 0.01, BotRegion{0, 0, screen.cols, screen.rows});
  if (!m) return 0.0;
  return m->score;
}

}  // namespace

TEST_CASE("template health: login/char/title templates match their real screens") {
  Vision vis(testbot::dist_templates(), 0.82);

  const cv::Mat login = load_shot("tpl_health_login.png");          // 01 login popup
  const cv::Mat char_select = load_shot("tpl_health_char_select.png");  // 04 char select
  const cv::Mat title_account = load_shot("tpl_health_title_account.png");  // 03 title panel
  const cv::Mat white_skip = load_shot("tpl_health_white_skip.png");  // snowy white cutscene

  const double login_score = best_score(vis, login, LOGIN_WINDOW_TEMPLATE);
  const double char_score = best_score(vis, char_select, CHAR_SELECT_TITLE_TEMPLATE);
  const double account_score = best_score(vis, title_account, TITLE_ACCOUNT_TEMPLATE);

  CHECK(login_score >= 0.90);
  CHECK(char_score >= 0.90);
  CHECK(account_score >= 0.55);

  // Must be visible through the actual production find() thresholds.
  CHECK(vis.find(login, LOGIN_WINDOW_TEMPLATE, std::nullopt,
                 BotRegion{0, 0, login.cols, login.rows})
            .has_value());
  CHECK(vis.find(char_select, CHAR_SELECT_TITLE_TEMPLATE, std::nullopt,
                 BotRegion{0, 0, char_select.cols, char_select.rows})
            .has_value());
  CHECK(vis.find(title_account, TITLE_ACCOUNT_TEMPLATE, std::nullopt,
                 BotRegion{0, 0, title_account.cols, title_account.rows})
            .has_value());
  // "แตะเพื่อข้าม" บนฉากหลังหิมะสีขาว (white_text) ต้องยังตรวจเจอ
  CHECK(vis.find(white_skip, "tap_to_skip", std::nullopt,
                 BotRegion{0, 0, white_skip.cols, white_skip.rows})
            .has_value());
}

TEST_CASE("template health: gather_prompt golden frame matches multiple item labels") {
  const std::filesystem::path harvest_templates =
      testbot::dist_templates().parent_path() / "modes" / "harvest" / "templates";
  Vision vis(harvest_templates, 0.82);

  const cv::Mat white_herb = load_shot("gather_prompt_white_herb.png");
  auto white_match = vis.find(white_herb, "nav/gather_prompt");
  REQUIRE(white_match.has_value());
  CHECK(white_match->score >= 0.85);

  const cv::Mat green_herb = load_shot("harvest_after_confirm.png");
  auto green_match = vis.find(green_herb, "nav/gather_prompt");
  REQUIRE(green_match.has_value());
  CHECK(green_match->score >= 0.85);
}

TEST_CASE("template health: gather label glyph matching identifies the selected item") {
  const std::filesystem::path harvest_templates =
      testbot::dist_templates().parent_path() / "modes" / "harvest" / "templates";
  Vision vis(harvest_templates, 0.82);

  const cv::Mat white_herb = load_shot("gather_prompt_white_herb.png");
  auto white_frame = vis.find(white_herb, "nav/gather_prompt");
  REQUIRE(white_frame.has_value());
  Vision::Region white_region{white_frame->x + 10, white_frame->y, white_frame->x + 60,
                              white_frame->y + 46};
  const double white_as_h2 =
      vis.glyph_error(white_herb, "label_icons/collect/herb_02", white_region);
  const double white_as_h1 =
      vis.glyph_error(white_herb, "label_icons/collect/herb_01", white_region);
  CHECK(white_as_h2 < 45.0);
  CHECK(white_as_h1 > 55.0);

  const cv::Mat green_herb = load_shot("harvest_after_confirm.png");
  auto green_frame = vis.find(green_herb, "nav/gather_prompt");
  REQUIRE(green_frame.has_value());
  Vision::Region green_region{green_frame->x + 10, green_frame->y, green_frame->x + 60,
                              green_frame->y + 46};
  const double green_as_h1 =
      vis.glyph_error(green_herb, "label_icons/collect/herb_01", green_region);
  const double green_as_h2 =
      vis.glyph_error(green_herb, "label_icons/collect/herb_02", green_region);
  CHECK(green_as_h1 < 40.0);
  CHECK(green_as_h2 > 55.0);

  // Snow-scene label: golden frame score is ~0.81 (threshold lowered to 0.75)
  // and glyph verification must still pick herb_01 (not herb_02).
  const cv::Mat snow_herb = load_shot("gather_prompt_snow_herb.png");
  auto snow_match = vis.find(snow_herb, "nav/gather_prompt");
  REQUIRE(snow_match.has_value());
  CHECK(snow_match->score >= 0.75);
  Vision::Region snow_region{snow_match->x + 10, snow_match->y, snow_match->x + 60,
                             snow_match->y + 46};
  CHECK(vis.glyph_error(snow_herb, "label_icons/collect/herb_01", snow_region) < 35.0);
  CHECK(vis.glyph_error(snow_herb, "label_icons/collect/herb_02", snow_region) > 45.0);
}

TEST_CASE("template health: templates do not false-positive on other screens") {
  Vision vis(testbot::dist_templates(), 0.82);

  const cv::Mat login = load_shot("tpl_health_login.png");
  const cv::Mat char_select = load_shot("tpl_health_char_select.png");
  const cv::Mat title_account = load_shot("tpl_health_title_account.png");
  CHECK(best_score(vis, title_account, "tap_to_skip") < 0.55);

  const double login_on_char = best_score(vis, char_select, LOGIN_WINDOW_TEMPLATE);
  const double login_on_account = best_score(vis, title_account, LOGIN_WINDOW_TEMPLATE);
  const double char_on_login = best_score(vis, login, CHAR_SELECT_TITLE_TEMPLATE);
  const double char_on_account = best_score(vis, title_account, CHAR_SELECT_TITLE_TEMPLATE);
  const double account_on_login = best_score(vis, login, TITLE_ACCOUNT_TEMPLATE);
  const double account_on_char = best_score(vis, char_select, TITLE_ACCOUNT_TEMPLATE);

  CHECK(login_on_char < 0.70);
  CHECK(login_on_account < 0.70);
  CHECK(char_on_login < 0.58);
  CHECK(char_on_account < 0.58);
  CHECK(account_on_login < 0.55);
  CHECK(account_on_char < 0.55);
}
