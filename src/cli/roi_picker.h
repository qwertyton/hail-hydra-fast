#pragma once

#include <opencv2/core/mat.hpp>

#include <optional>
#include <string>

namespace hail_hydra {

struct RoiRect {
  int x = 0;
  int y = 0;
  int w = 0;
  int h = 0;
};

// Simple Win32/GDI ROI picker replacing cv2.selectROI (we do not link highgui).
// Drag to select, ENTER = accept, C/ESC = cancel. Returns std::nullopt on
// cancel or when no interactive console/window is available (*error set).
std::optional<RoiRect> pick_roi_interactive(const cv::Mat& image, std::string* error);

}  // namespace hail_hydra
