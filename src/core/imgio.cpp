#include "core/imgio.h"

#include "core/utf8.h"

#include <opencv2/imgcodecs.hpp>

#include <cstdio>
#include <vector>

namespace hail_hydra {

std::optional<cv::Mat> imdecode_bytes(std::string_view bytes, int flags) {
  if (bytes.empty()) return std::nullopt;
  cv::Mat buf(1, static_cast<int>(bytes.size()), CV_8UC1,
              const_cast<char*>(bytes.data()));  // imdecode does not modify input
  cv::Mat out = cv::imdecode(buf, flags);
  if (out.empty()) return std::nullopt;
  return out;
}

std::optional<cv::Mat> imread_unicode(const std::filesystem::path& path, int flags) {
  std::string data;
  try {
    data = read_file_bytes(path);
  } catch (...) {
    return std::nullopt;
  }
  return imdecode_bytes(data, flags);
}

bool imwrite_unicode(const std::filesystem::path& path, const cv::Mat& img, const std::string& ext) {
  std::string suffix = ext;
  if (suffix.empty()) suffix = path_to_utf8(path.extension());
  if (suffix.empty()) suffix = ".png";
  if (suffix.front() != '.') suffix.insert(suffix.begin(), '.');
  std::vector<unsigned char> buf;
  try {
    if (!cv::imencode(suffix, img, buf)) return false;
  } catch (...) {
    return false;
  }
  try {
    ensure_parent_dir(path);
  } catch (...) {
    return false;
  }
  FILE* fh = nullptr;
  if (_wfopen_s(&fh, path.wstring().c_str(), L"wb") != 0 || fh == nullptr) return false;
  const size_t written = buf.empty() ? 0 : std::fwrite(buf.data(), 1, buf.size(), fh);
  std::fclose(fh);
  return written == buf.size();
}

}  // namespace hail_hydra
