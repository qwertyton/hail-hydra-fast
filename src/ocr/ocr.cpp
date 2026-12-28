#include "ocr/ocr.h"

#include "core/imgio.h"
#include "core/json_util.h"
#include "core/paths.h"
#include "core/utf8.h"
#include "device/win_process.h"

#include <opencv2/imgproc.hpp>

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Security.Cryptography.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/base.h>

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace fs = std::filesystem;

namespace hail_hydra {

namespace {

std::string strip_ws(const std::string& s) {
  size_t b = 0;
  size_t e = s.size();
  auto is_ws = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; };
  while (b < e && is_ws(static_cast<unsigned char>(s[b]))) ++b;
  while (e > b && is_ws(static_cast<unsigned char>(s[e - 1]))) --e;
  return s.substr(b, e - b);
}

int json_int(const Json& item, const char* key) {
  if (!item.is_object()) return 0;
  auto it = item.find(key);
  if (it == item.end() || it->is_null()) return 0;
  if (it->is_number_integer()) return static_cast<int>(it->get<long long>());
  if (it->is_number_unsigned()) return static_cast<int>(it->get<unsigned long long>());
  if (it->is_number_float()) return static_cast<int>(it->get<double>());
  if (it->is_boolean()) return it->get<bool>() ? 1 : 0;
  if (it->is_string()) {
    try {
      return std::stoi(it->get<std::string>());
    } catch (...) {
    }
  }
  return 0;
}

std::string json_text(const Json& item, const char* key) {
  if (!item.is_object()) return {};
  auto it = item.find(key);
  if (it == item.end() || it->is_null()) return {};
  if (it->is_string()) return it->get<std::string>();
  if (it->is_boolean()) return it->get<bool>() ? "True" : "False";
  if (it->is_number_integer()) return std::to_string(it->get<long long>());
  if (it->is_number_unsigned()) return std::to_string(it->get<unsigned long long>());
  if (it->is_number_float()) return it->dump();
  return {};
}

long round_even(double v) { return std::lrint(v); }

}  // namespace

std::string normalize_text(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (const char c : text) {
    if (c >= 'A' && c <= 'Z') {
      out.push_back(static_cast<char>(c - 'A' + 'a'));
    } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
      out.push_back(c);
    }
  }
  return out;
}

std::string ocr_normalize_text(std::string_view text) { return normalize_text(text); }

OcrEngine::OcrEngine(std::string backend, std::filesystem::path ocr_script)
    : backend_(std::move(backend)), script_(std::move(ocr_script)) {}

std::filesystem::path OcrEngine::resolve_script() const {
  if (!script_.empty()) return script_;
  return app_root() / L"bot" / L"ocr.ps1";
}

std::vector<OcrLine> OcrEngine::recognize_powershell(const cv::Mat& image, double timeout_sec) {
  last_error_.clear();
  std::vector<OcrLine> result;
  if (image.empty()) return result;
  static std::atomic<unsigned long long> counter{0};
  const fs::path tmp = std::filesystem::temp_directory_path() /
                       ("hlo_ocr_" + std::to_string(GetCurrentProcessId()) + "_" +
                        std::to_string(counter.fetch_add(1)) + ".png");
  struct Cleanup {
    std::filesystem::path p;
    ~Cleanup() {
      std::error_code ec;
      std::filesystem::remove(p, ec);
    }
  } cleanup{tmp};

  if (!imwrite_unicode(tmp, image, ".png")) {
    last_error_ = "เขียนภาพชั่วคราวไม่สำเร็จ";
    return result;
  }

  const std::string system_root =
      [] {
        char* value = nullptr;
        size_t len = 0;
        std::string out = R"(C:\Windows)";
        if (_dupenv_s(&value, &len, "SystemRoot") == 0 && value != nullptr) {
          out = value;
          std::free(value);
        }
        return out;
      }();
  const fs::path powershell = path_from_utf8(system_root) / L"System32" / L"WindowsPowerShell" /
                              L"v1.0" / L"powershell.exe";
  const fs::path script = resolve_script();
  try {
    const ProcessResult res =
        run_process(powershell,
                    {"-NoProfile", "-ExecutionPolicy", "Bypass", "-File", path_to_utf8(script),
                     "-Path", path_to_utf8(tmp)},
                    timeout_sec);
    if (res.timed_out) {
      last_error_ = "TimeoutExpired: OCR powershell timed out";
      return result;
    }
    const std::string raw = strip_ws(utf8_lossy(res.stdout_data));
    if (raw.empty()) {
      const std::string err = strip_ws(utf8_lossy(res.stderr_data));
      std::string message = err.empty() ? ("powershell exit " + std::to_string(res.exit_code)) : err;
      if (message.size() > 300) message.resize(300);
      last_error_ = message;
      return result;
    }
    Json data;
    try {
      data = Json::parse(raw);
    } catch (const std::exception& e) {
      last_error_ = std::string("JSONDecodeError: ") + e.what();
      return result;
    }
    if (data.is_object()) {
      Json arr = Json::array();
      arr.push_back(data);
      data = std::move(arr);
    }
    if (!data.is_array()) {
      last_error_ = "JSONDecodeError: OCR output is not a list";
      return result;
    }
    for (const auto& item : data) {
      if (!item.is_object()) continue;
      const std::string text = strip_ws(json_text(item, "text"));
      if (text.empty()) continue;
      OcrLine line;
      line.text = text;
      line.x = json_int(item, "x");
      line.y = json_int(item, "y");
      line.w = json_int(item, "w");
      line.h = json_int(item, "h");
      result.push_back(std::move(line));
    }
  } catch (const std::exception& e) {
    last_error_ = std::string("Exception: ") + e.what();
    return {};
  }
  return result;
}

std::vector<OcrLine> OcrEngine::recognize_winrt(const cv::Mat& image) {
  using namespace winrt::Windows::Graphics::Imaging;
  using namespace winrt::Windows::Media::Ocr;
  using namespace winrt::Windows::Security::Cryptography;
  using namespace winrt::Windows::Storage::Streams;

  last_error_.clear();
  std::vector<OcrLine> result;
  if (image.empty()) return result;
  try {
    try {
      winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (...) {
      // Already initialized on this thread (possibly STA) — continue.
    }
    cv::Mat bgra;
    if (image.channels() == 3) {
      cv::cvtColor(image, bgra, cv::COLOR_BGR2BGRA);
    } else if (image.channels() == 4) {
      bgra = image;
    } else if (image.channels() == 1) {
      cv::cvtColor(image, bgra, cv::COLOR_GRAY2BGRA);
    } else {
      last_error_ = "unsupported image channel count";
      return result;
    }
    if (!bgra.isContinuous()) bgra = bgra.clone();

    const uint32_t width = static_cast<uint32_t>(bgra.cols);
    const uint32_t height = static_cast<uint32_t>(bgra.rows);
    const size_t byte_count = static_cast<size_t>(width) * height * 4;
    const IBuffer buffer = CryptographicBuffer::CreateFromByteArray(
        winrt::array_view<const uint8_t>(bgra.data, bgra.data + byte_count));
    const SoftwareBitmap bitmap = SoftwareBitmap::CreateCopyFromBuffer(
        buffer, BitmapPixelFormat::Bgra8, static_cast<int32_t>(width), static_cast<int32_t>(height),
        BitmapAlphaMode::Premultiplied);

    const winrt::Windows::Media::Ocr::OcrEngine engine =
        winrt::Windows::Media::Ocr::OcrEngine::TryCreateFromUserProfileLanguages();
    if (!engine) {
      last_error_ = "ไม่สามารถสร้าง OcrEngine จากภาษาโปรไฟล์ผู้ใช้ได้";
      return result;
    }
    const OcrResult ocr = engine.RecognizeAsync(bitmap).get();
    for (const auto& line : ocr.Lines()) {
      double min_x = std::numeric_limits<double>::max();
      double min_y = std::numeric_limits<double>::max();
      double max_x = 0.0;
      double max_y = 0.0;
      for (const auto& word : line.Words()) {
        const auto rect = word.BoundingRect();
        min_x = std::min<double>(min_x, rect.X);
        min_y = std::min<double>(min_y, rect.Y);
        max_x = std::max<double>(max_x, rect.X + rect.Width);
        max_y = std::max<double>(max_y, rect.Y + rect.Height);
      }
      if (min_x == std::numeric_limits<double>::max()) continue;
      OcrLine out;
      out.text = winrt::to_string(line.Text());
      out.x = static_cast<int>(round_even(min_x));
      out.y = static_cast<int>(round_even(min_y));
      out.w = static_cast<int>(round_even(max_x - min_x));
      out.h = static_cast<int>(round_even(max_y - min_y));
      result.push_back(std::move(out));
    }
  } catch (const winrt::hresult_error& e) {
    last_error_ = "hresult_error: " + winrt::to_string(e.message());
    return {};
  } catch (const std::exception& e) {
    last_error_ = std::string("Exception: ") + e.what();
    return {};
  }
  return result;
}

std::vector<OcrLine> OcrEngine::recognize(const cv::Mat& image, double timeout_sec) {
  if (backend_ == "powershell") {
    return recognize_powershell(image, timeout_sec);
  }
  // "winrt" / "auto": in-process first, fall back to PowerShell on failure.
  auto lines = recognize_winrt(image);
  if (!lines.empty() || last_error_.empty()) return lines;
  return recognize_powershell(image, timeout_sec);
}

}  // namespace hail_hydra
