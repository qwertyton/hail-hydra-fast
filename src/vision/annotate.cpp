#include "vision/vision.h"

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace hail_hydra {

cv::Mat Vision::annotate(const cv::Mat& screen, const std::vector<Match>& matches) {
  cv::Mat out = screen.clone();
  const int min_dim = std::min(out.rows, out.cols);
  const int thickness = std::max(1, static_cast<int>(std::nearbyint(min_dim / 540.0)));
  const double font_scale = std::max(0.45, min_dim / 2200.0);
  for (const auto& m : matches) {
    const cv::Scalar color(0, 220, 0);
    cv::rectangle(out, cv::Point(m.x, m.y), cv::Point(m.x + m.w, m.y + m.h), color, thickness);
    char score_buf[64];
    std::snprintf(score_buf, sizeof(score_buf), "%.2f", m.score);
    const std::string label = m.name + " " + score_buf;
    const cv::Point origin(m.x, std::max(16, m.y - 6));
    cv::putText(out, label, origin, cv::FONT_HERSHEY_SIMPLEX, font_scale, cv::Scalar(0, 0, 0),
                thickness + 2, cv::LINE_AA);
    cv::putText(out, label, origin, cv::FONT_HERSHEY_SIMPLEX, font_scale, color, thickness,
                cv::LINE_AA);
  }
  return out;
}

}  // namespace hail_hydra
