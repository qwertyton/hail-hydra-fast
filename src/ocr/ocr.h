#pragma once

#include <opencv2/core/mat.hpp>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace hail_hydra {

struct OcrLine {
  std::string text;
  int x = 0;
  int y = 0;
  int w = 0;
  int h = 0;
};

// Python bot.ocr.normalize_text: lowercase and keep only [a-z0-9].
std::string normalize_text(std::string_view text);
std::string ocr_normalize_text(std::string_view text);

// Port of bot/ocr.py + bot/ocr.ps1 with two backends:
//   "powershell" — spawn powershell.exe + bot/ocr.ps1 (legacy Python path)
//   "winrt" / "auto" (Phase 6 default) — in-process Windows.Media.Ocr via
//                      C++/WinRT, falling back to the PowerShell backend if the
//                      engine cannot be created or throws.
class OcrEngine {
 public:
  explicit OcrEngine(std::string backend = "auto",
                     std::filesystem::path ocr_script = {});

  std::vector<OcrLine> recognize(const cv::Mat& image, double timeout_sec = 10.0);

  const std::string& last_error() const { return last_error_; }
  const std::string& backend() const { return backend_; }

  // Explicit backend entry points (also used by tests).
  std::vector<OcrLine> recognize_powershell(const cv::Mat& image, double timeout_sec);
  std::vector<OcrLine> recognize_winrt(const cv::Mat& image);

 private:
  std::filesystem::path resolve_script() const;

  std::string backend_;
  std::filesystem::path script_;
  std::string last_error_;
};

}  // namespace hail_hydra
