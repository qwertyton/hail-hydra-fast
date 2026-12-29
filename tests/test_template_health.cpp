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
