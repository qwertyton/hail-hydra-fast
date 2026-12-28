#include "core/version.h"

#include <hail_hydra/version.h>

#include <opencv2/core/version.hpp>
#include <nlohmann/json.hpp>

#include <string>

namespace hail_hydra {

std::string_view version() { return HAIL_HYDRA_VERSION; }

std::string build_info() {
  std::string out;
  out += "hail-hydra ";
  out += HAIL_HYDRA_VERSION;
  out += " (OpenCV ";
  out += CV_VERSION;
  out += ", nlohmann/json ";
  out += std::to_string(NLOHMANN_JSON_VERSION_MAJOR);
  out += ".";
  out += std::to_string(NLOHMANN_JSON_VERSION_MINOR);
  out += ".";
  out += std::to_string(NLOHMANN_JSON_VERSION_PATCH);
  out += ")";
  return out;
}

}  // namespace hail_hydra
