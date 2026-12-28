#include <doctest/doctest.h>

#include "core/version.h"

#include <hail_hydra/version.h>

#include <nlohmann/json.hpp>

#include <string>

TEST_CASE("version string is populated") {
  CHECK(std::string(hail_hydra::version()) == std::string(HAIL_HYDRA_VERSION));
  CHECK_FALSE(hail_hydra::version().empty());
}

TEST_CASE("build info mentions core dependencies") {
  const std::string info = hail_hydra::build_info();
  CHECK(info.find("OpenCV") != std::string::npos);
  CHECK(info.find("nlohmann/json") != std::string::npos);
}

TEST_CASE("nlohmann/json round-trips UTF-8 Thai text") {
  nlohmann::json j;
  j["message"] = "\xe0\xb8\xaa\xe0\xb8\xa7\xe0\xb8\xb1\xe0\xb8\xaa\xe0\xb8\x94\xe0\xb8\xb5";
  const std::string dumped = j.dump();
  const auto parsed = nlohmann::json::parse(dumped);
  CHECK(parsed["message"] == j["message"]);
}
