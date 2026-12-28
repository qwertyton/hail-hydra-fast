#pragma once

#include <opencv2/core/mat.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace hail_hydra {

// Unicode-safe image IO mirroring bot/imgio.py (bytes through Python file IO,
// decoded/encoded by OpenCV). imread returns std::nullopt where Python returns None.
std::optional<cv::Mat> imread_unicode(const std::filesystem::path& path,
                                      int flags = 1 /* cv::IMREAD_COLOR */);
std::optional<cv::Mat> imdecode_bytes(std::string_view bytes, int flags = 1);
bool imwrite_unicode(const std::filesystem::path& path, const cv::Mat& img,
                     const std::string& ext = "");

}  // namespace hail_hydra
