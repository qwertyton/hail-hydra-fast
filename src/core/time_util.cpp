#include "core/time_util.h"

#include <windows.h>

#include <chrono>

namespace hail_hydra {

double now_sec() {
  using namespace std::chrono;
  static const auto steady0 = steady_clock::now();
  static const double wall0 =
      static_cast<double>(duration_cast<microseconds>(system_clock::now().time_since_epoch()).count()) /
      1e6;
  const double elapsed =
      static_cast<double>(duration_cast<microseconds>(steady_clock::now() - steady0).count()) / 1e6;
  return wall0 + elapsed;
}

std::int64_t steady_ms() {
  using namespace std::chrono;
  static const auto start = steady_clock::now();
  return duration_cast<milliseconds>(steady_clock::now() - start).count();
}

void sleep_seconds(double seconds) {
  if (seconds <= 0.0) return;
  const auto ms = static_cast<DWORD>(seconds * 1000.0 + 0.5);
  if (ms > 0) Sleep(ms);
}

}  // namespace hail_hydra
