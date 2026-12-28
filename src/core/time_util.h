#pragma once

#include <cstdint>

namespace hail_hydra {

// time.time() equivalent: steady clock anchored to the wall clock once so it
// never jumps backwards. Returns seconds since Unix epoch as a double.
double now_sec();

// Monotonic milliseconds since process start (for bench / timeouts).
std::int64_t steady_ms();

// Sleep that can be interrupted by a stop predicate polled every <= 100ms.
// (Plain Sleep wrapper for now; automation adds stop checks.)
void sleep_seconds(double seconds);

}  // namespace hail_hydra
