#pragma once

#include <string>
#include <string_view>

namespace hail_hydra {

// Application version string, e.g. "0.1.0".
std::string_view version();

// Kernel-level dependency versions for diagnostics (OpenCV, nlohmann/json).
std::string build_info();

}  // namespace hail_hydra
