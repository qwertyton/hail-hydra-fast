#pragma once

#include <string>
#include <vector>

namespace hail_hydra {

// Dev-only microbenchmark command: `hail-hydra bench [--runs N] [--json]
// [--source PATH] [--serial SERIAL]` (SPEC.md section 7).
int bench_main(const std::vector<std::string>& args);

}  // namespace hail_hydra
