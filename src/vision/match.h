#pragma once

#include <string>
#include <utility>

namespace hail_hydra {

// Mirrors bot/vision.py Match.
struct Match {
  std::string name;
  double score = 0.0;
  int x = 0;
  int y = 0;
  int w = 0;
  int h = 0;

  std::pair<int, int> center() const { return {x + w / 2, y + h / 2}; }
};

// Python Vision._overlap(a, b).
inline double match_overlap(const Match& a, const Match& b) {
  const int ix1 = a.x > b.x ? a.x : b.x;
  const int iy1 = a.y > b.y ? a.y : b.y;
  const int ax2 = a.x + a.w;
  const int bx2 = b.x + b.w;
  const int ix2 = ax2 < bx2 ? ax2 : bx2;
  const int ay2 = a.y + a.h;
  const int by2 = b.y + b.h;
  const int iy2 = ay2 < by2 ? ay2 : by2;
  if (ix2 <= ix1 || iy2 <= iy1) return 0.0;
  const double inter = static_cast<double>(ix2 - ix1) * static_cast<double>(iy2 - iy1);
  const long long area_a = static_cast<long long>(a.w) * a.h;
  const long long area_b = static_cast<long long>(b.w) * b.h;
  return inter / static_cast<double>(area_a < area_b ? area_a : area_b);
}

}  // namespace hail_hydra
