#include "vision/vision.h"

#include "core/imgio.h"
#include "core/time_util.h"
#include "core/utf8.h"

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace hail_hydra {

namespace {

std::string lower_ascii(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

bool json_truthy(const Json& v) {
  if (v.is_null()) return false;
  if (v.is_boolean()) return v.get<bool>();
  if (v.is_number_integer()) return v.get<long long>() != 0;
  if (v.is_number_unsigned()) return v.get<unsigned long long>() != 0;
  if (v.is_number_float()) return v.get<double>() != 0.0;
  if (v.is_string()) return !v.get<std::string>().empty();
  if (v.is_array() || v.is_object()) return !v.empty();
  return true;
}

// Python float(x) for JSON values (numbers, numeric strings, booleans).
double py_float(const Json& v) {
  if (v.is_boolean()) return v.get<bool>() ? 1.0 : 0.0;
  if (v.is_number()) return v.get<double>();
  if (v.is_string()) {
    const std::string s = v.get<std::string>();
    size_t idx = 0;
    const double d = std::stod(s, &idx);
    if (idx == 0) throw std::invalid_argument("not a number");
    return d;
  }
  throw std::invalid_argument("not a number");
}

// Python int(x): numbers truncate toward zero, strings must be integers,
// bools are 0/1.
int py_int(const Json& v) {
  if (v.is_boolean()) return v.get<bool>() ? 1 : 0;
  if (v.is_number_integer()) return static_cast<int>(v.get<long long>());
  if (v.is_number_unsigned()) return static_cast<int>(v.get<unsigned long long>());
  if (v.is_number_float()) return static_cast<int>(v.get<double>());
  if (v.is_string()) {
    const std::string s = v.get<std::string>();
    size_t idx = 0;
    const int i = std::stoi(s, &idx);
    while (idx < s.size() && (s[idx] == ' ' || s[idx] == '\t')) ++idx;
    if (idx != s.size()) throw std::invalid_argument("not an integer");
    return i;
  }
  throw std::invalid_argument("not an integer");
}

std::string py_str(const Json& v) {
  if (v.is_string()) return v.get<std::string>();
  if (v.is_boolean()) return v.get<bool>() ? "True" : "False";
  if (v.is_null()) return "None";
  if (v.is_number_integer()) return std::to_string(v.get<long long>());
  if (v.is_number_unsigned()) return std::to_string(v.get<unsigned long long>());
  return v.dump();
}

}  // namespace

// ------------------------------------------------------------------ thread pool

class Vision::BatchPool {
 public:
  explicit BatchPool(int workers) : worker_count_(std::max(1, workers)) {
    for (int i = 0; i < worker_count_; ++i) {
      threads_.emplace_back([this] { worker_loop(); });
    }
  }

  ~BatchPool() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stop_ = true;
      ++generation_;
    }
    cv_.notify_all();
    for (auto& t : threads_) {
      if (t.joinable()) t.join();
    }
  }

  BatchPool(const BatchPool&) = delete;
  BatchPool& operator=(const BatchPool&) = delete;

  void parallel_for(size_t count, const std::function<void(size_t)>& fn) {
    if (count == 0) return;
    // Calls are serialized (the engine issues one batch at a time).
    std::lock_guard<std::mutex> job_lock(job_mutex_);
    {
      std::lock_guard<std::mutex> lock(mutex_);
      job_fn_ = &fn;
      job_count_ = count;
      job_next_ = 0;
      job_remaining_ = count;
      job_error_ = nullptr;
      ++generation_;
    }
    cv_.notify_all();
    run_tasks();
    std::unique_lock<std::mutex> lock(mutex_);
    done_cv_.wait(lock, [this] { return job_remaining_ == 0; });
    job_fn_ = nullptr;
    job_count_ = 0;
    if (job_error_) std::rethrow_exception(job_error_);
  }

  int worker_count() const { return worker_count_; }

 private:
  void run_tasks() {
    for (;;) {
      const std::function<void(size_t)>* fn = nullptr;
      size_t index = 0;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        if (job_remaining_ == 0 || job_next_ >= job_count_ || job_fn_ == nullptr) break;
        index = job_next_++;
        fn = job_fn_;
      }
      try {
        (*fn)(index);
      } catch (...) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!job_error_) job_error_ = std::current_exception();
      }
      {
        std::lock_guard<std::mutex> lock(mutex_);
        if (job_remaining_ > 0 && --job_remaining_ == 0) done_cv_.notify_all();
      }
    }
  }

  void worker_loop() {
    uint64_t seen_generation = 0;
    for (;;) {
      {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [this, seen_generation] {
          return stop_ || generation_ != seen_generation;
        });
        if (stop_) return;
        seen_generation = generation_;
      }
      run_tasks();
    }
  }

  int worker_count_ = 1;
  std::vector<std::thread> threads_;
  std::mutex job_mutex_;
  std::mutex mutex_;
  std::condition_variable cv_;
  std::condition_variable done_cv_;
  bool stop_ = false;
  uint64_t generation_ = 0;
  const std::function<void(size_t)>* job_fn_ = nullptr;
  size_t job_count_ = 0;
  size_t job_next_ = 0;
  size_t job_remaining_ = 0;
  std::exception_ptr job_error_;
};

// ------------------------------------------------------------------ frame cache

struct Vision::FrameCacheState {
  cv::Mat frame_ref;  // keeps the current frame buffer alive (prevents address reuse)
  const uchar* data = nullptr;
  int rows = 0;
  int cols = 0;
  int type = 0;
  size_t step = 0;
  uint64_t gen = 0;
  bool valid = false;
  std::unordered_map<std::string, std::optional<Match>> find_cache;
  std::unordered_map<std::string, bool> exists_cache;
};

Vision::Vision(std::filesystem::path templates_dir, double threshold, int match_threads)
    : templates_dir_(std::move(templates_dir)),
      threshold_(threshold),
      frame_state_(std::make_unique<FrameCacheState>()) {
  match_threads_.store(match_threads);
}

Vision::~Vision() {
  preload_stop_.store(true);
  wait_preload();
  pool_.reset();
}

int Vision::effective_workers() const {
  const int threads = match_threads_.load();
  if (threads == 1) return 1;
  if (threads <= 0) {
    unsigned hw = std::thread::hardware_concurrency();
    if (hw == 0) hw = 4;
    return static_cast<int>(std::min<unsigned>(8u, hw));
  }
  return std::min(threads, 64);
}

void Vision::set_match_threads(int threads) {
  match_threads_.store(threads);
  clear_frame_cache();
  std::lock_guard<std::mutex> lock(executor_mutex_);
  pool_.reset();
  pool_workers_ = 0;
}

std::string Vision::make_cache_key(const std::string& name, double thr,
                                   const std::optional<Region>& region) {
  std::string key;
  key.reserve(name.size() + 48);
  key += name;
  key.push_back('\x1f');
  uint64_t bits = 0;
  static_assert(sizeof(bits) == sizeof(thr));
  std::memcpy(&bits, &thr, sizeof(bits));
  key.append(reinterpret_cast<const char*>(&bits), sizeof(bits));
  key.push_back('\x1f');
  if (region) {
    for (int i = 0; i < 4; ++i) {
      if (i) key.push_back(',');
      key += std::to_string((*region)[i]);
    }
  } else {
    key.push_back('n');
  }
  return key;
}

void Vision::touch_frame(const cv::Mat& screen) {
  std::lock_guard<std::mutex> lock(frame_mutex_);
  auto& st = *frame_state_;
  const bool same = st.valid && !screen.empty() && st.data == screen.data &&
                    st.rows == screen.rows && st.cols == screen.cols &&
                    st.type == screen.type() && st.step == screen.step;
  if (!same) {
    ++st.gen;
    st.frame_ref = screen;
    st.data = screen.data;
    st.rows = screen.rows;
    st.cols = screen.cols;
    st.type = screen.type();
    st.step = screen.step;
    st.valid = !screen.empty();
    st.find_cache.clear();
    st.exists_cache.clear();
  }
}

void Vision::set_frame(const cv::Mat& screen) {
  if (!optimization_enabled()) return;
  std::lock_guard<std::mutex> lock(frame_mutex_);
  auto& st = *frame_state_;
  ++st.gen;
  st.frame_ref = screen;
  st.data = screen.data;
  st.rows = screen.rows;
  st.cols = screen.cols;
  st.type = screen.type();
  st.step = screen.step;
  st.valid = !screen.empty();
  st.find_cache.clear();
  st.exists_cache.clear();
}

void Vision::clear_frame_cache() {
  std::lock_guard<std::mutex> lock(frame_mutex_);
  auto& st = *frame_state_;
  ++st.gen;
  st.frame_ref.release();
  st.data = nullptr;
  st.rows = 0;
  st.cols = 0;
  st.type = 0;
  st.step = 0;
  st.valid = false;
  st.find_cache.clear();
  st.exists_cache.clear();
}

std::size_t Vision::frame_generation() const {
  std::lock_guard<std::mutex> lock(frame_mutex_);
  return static_cast<std::size_t>(frame_state_->gen);
}

void Vision::preload(const std::vector<std::string>& names) {
  for (const auto& name : names) {
    try {
      load(name);
    } catch (...) {
      // Missing/broken templates are ignored here; normal use reports the error.
    }
  }
}

void Vision::preload_async(const std::vector<std::string>& names) {
  if (!optimization_enabled() || names.empty()) return;
  std::lock_guard<std::mutex> lock(preload_mutex_);
  if (preload_thread_.joinable()) preload_thread_.join();
  preload_stop_.store(false);
  preload_thread_ = std::thread([this, names] {
    for (const auto& name : names) {
      if (preload_stop_.load()) break;
      try {
        load(name);
      } catch (...) {
      }
    }
  });
}

void Vision::wait_preload() {
  std::lock_guard<std::mutex> lock(preload_mutex_);
  if (preload_thread_.joinable()) preload_thread_.join();
}

std::optional<std::filesystem::path> Vision::resolve(const std::string& name) const {
  std::error_code ec;
  // Path(name) is checked literally first.
  const auto direct = path_from_utf8(name);
  if (std::filesystem::is_regular_file(direct, ec)) return direct;
  const auto& dir = templates_dir_;
  const auto dir_name = dir / path_from_utf8(name);
  if (std::filesystem::is_regular_file(dir_name, ec)) return dir_name;
  for (const char* ext : {".png", ".jpg", ".jpeg", ".bmp"}) {
    const auto candidate = dir / path_from_utf8(name + ext);
    if (std::filesystem::is_regular_file(candidate, ec)) return candidate;
  }
  return std::nullopt;
}

bool Vision::exists(const std::string& name) const {
  if (optimization_enabled()) {
    std::lock_guard<std::mutex> lock(frame_mutex_);
    const auto& st = *frame_state_;
    if (st.valid) {
      auto it = st.exists_cache.find(name);
      if (it != st.exists_cache.end()) return it->second;
    }
  }
  const bool found = resolve(name).has_value();
  if (optimization_enabled()) {
    std::lock_guard<std::mutex> lock(frame_mutex_);
    auto& st = *frame_state_;
    if (st.valid) st.exists_cache.emplace(name, found);
  }
  return found;
}

std::vector<std::string> Vision::template_names() const {
  std::vector<std::string> names;
  std::error_code ec;
  if (!std::filesystem::is_directory(templates_dir_, ec)) return names;
  for (std::filesystem::directory_iterator it(templates_dir_, ec), end; !ec && it != end;
       it.increment(ec)) {
    std::error_code file_ec;
    if (!it->is_regular_file(file_ec)) continue;
    const std::string ext = lower_ascii(path_to_utf8(it->path().extension()));
    if (ext != ".png" && ext != ".jpg" && ext != ".jpeg" && ext != ".bmp") continue;
    names.push_back(path_to_utf8(it->path().stem()));
  }
  std::sort(names.begin(), names.end());
  return names;
}

void Vision::clear_cache() {
  {
    std::lock_guard<std::mutex> lock(load_mutex_);
    cache_.clear();
  }
  clear_frame_cache();
}

const TemplateInfo& Vision::load(const std::string& name) {
  {
    std::lock_guard<std::mutex> lock(load_mutex_);
    auto found = cache_.find(name);
    if (found != cache_.end()) return *found->second;
  }

  const auto path_opt = resolve(name);
  if (!path_opt) {
    throw std::runtime_error("ไม่พบ template '" + name + "' ใน " + path_to_utf8(templates_dir_) +
                             " — สร้างก่อนด้วย: python bot.py pick " + name);
  }
  const auto& path = *path_opt;

  auto info_ptr = std::make_unique<TemplateInfo>();
  TemplateInfo& info = *info_ptr;
  info.path = path;

  // ---- sidecar JSON (any error resets everything to defaults) ----
  const auto meta_path = std::filesystem::path(path).replace_extension(".json");
  std::error_code ec;
  if (std::filesystem::is_regular_file(meta_path, ec)) {
    try {
      const std::string meta_text = read_text_file(meta_path);
      Json meta;
      try {
        meta = Json::parse(meta_text);
      } catch (...) {
        meta = Json();  // invalid JSON -> defaults
      }
      if (meta.is_object()) {
        std::string mode = "rgb";
        std::optional<double> threshold;
        std::optional<std::array<int, 4>> region;
        std::optional<std::pair<int, int>> click_offset;
        int mask_min = 180;
        int mask_spread = 40;
        bool gray = false;

        auto get = [&](const char* key) -> const Json* {
          auto it = meta.find(key);
          return it == meta.end() ? nullptr : &(*it);
        };
        if (const Json* v = get("mode")) mode = lower_ascii(py_str(*v));
        if (const Json* v = get("threshold"); v && !v->is_null()) threshold = py_float(*v);
        if (const Json* v = get("region"); v && !v->is_null()) {
          const Json& r = *v;
          if (r.is_array() && r.size() == 4) {
            region = Region{static_cast<int>(py_float(r[0])), static_cast<int>(py_float(r[1])),
                            static_cast<int>(py_float(r[2])), static_cast<int>(py_float(r[3]))};
          }
        }
        if (const Json* v = get("click_offset"); v && !v->is_null()) {
          const Json& c = *v;
          if (c.is_array() && c.size() == 2) {
            click_offset = std::make_pair(static_cast<int>(py_float(c[0])),
                                          static_cast<int>(py_float(c[1])));
          }
        }
        if (const Json* v = get("mask_min"); v && !v->is_null()) mask_min = py_int(*v);
        if (const Json* v = get("mask_spread"); v && !v->is_null()) mask_spread = py_int(*v);
        if (const Json* v = get("gray"); v && json_truthy(*v)) gray = true;

        info.mode = mode;
        info.threshold = threshold;
        info.region = region;
        info.click_offset = click_offset;
        info.mask_min = mask_min;
        info.mask_spread = mask_spread;
        info.gray = gray;
      }
    } catch (...) {
      // Python except (JSONDecodeError, OSError, TypeError, ValueError): reset all.
      info.mode = "rgb";
      info.threshold.reset();
      info.region.reset();
      info.click_offset.reset();
      info.mask_min = 180;
      info.mask_spread = 40;
      info.gray = false;
    }
  }

  // ---- image ----
  auto raw_opt = imread_unicode(path, cv::IMREAD_UNCHANGED);
  if (!raw_opt || raw_opt->empty()) {
    throw std::runtime_error("เปิดไฟล์ template ไม่ได้: " + path_to_utf8(path));
  }
  cv::Mat raw = *raw_opt;
  if (raw.channels() == 1) {
    cv::Mat bgr;
    cv::cvtColor(raw, bgr, cv::COLOR_GRAY2BGR);
    raw = bgr;
  }
  const bool has_alpha = raw.channels() == 4;
  info.has_alpha = has_alpha;

  if (info.mode == "white_text") {
    if (!has_alpha) {
      throw std::runtime_error("template โหมด white_text ต้องเป็น PNG แบบ RGBA: " +
                               path_to_utf8(path));
    }
    cv::Mat alpha;
    cv::extractChannel(raw, alpha, 3);
    cv::Mat mask;
    cv::threshold(alpha, mask, 127, 255, cv::THRESH_BINARY);
    raw = mask;
  } else {
    if (has_alpha) {
      cv::Mat alpha;
      cv::extractChannel(raw, alpha, 3);
      double min_val = 0.0;
      double max_val = 0.0;
      cv::minMaxLoc(alpha, &min_val, &max_val);
      if (static_cast<int>(min_val) < 250) {
        cv::Mat mask;
        cv::threshold(alpha, mask, 127, 255, cv::THRESH_BINARY);
        info.mask = mask;
      }
      cv::Mat bgr;
      cv::cvtColor(raw, bgr, cv::COLOR_BGRA2BGR);
      raw = bgr;
    }
  }

  if (info.gray && info.mode != "white_text") {
    if (raw.channels() == 3) {
      cv::Mat gray;
      cv::cvtColor(raw, gray, cv::COLOR_BGR2GRAY);
      raw = gray;
    }
    info.mask.release();
  }

  info.img = raw;
  info.w = raw.cols;
  info.h = raw.rows;

  std::lock_guard<std::mutex> lock(load_mutex_);
  auto [it, inserted] = cache_.emplace(name, std::move(info_ptr));
  (void)inserted;
  return *it->second;
}

double Vision::effective_threshold(const TemplateInfo& tpl,
                                   std::optional<double> threshold) const {
  if (threshold) return *threshold;
  if (tpl.threshold) return *tpl.threshold;
  return threshold_;
}

double Vision::threshold_for(const std::string& name, std::optional<double> threshold) {
  return effective_threshold(load(name), threshold);
}

std::optional<std::pair<int, int>> Vision::click_offset(const std::string& name) {
  return load(name).click_offset;
}

cv::Mat Vision::white_mask(const cv::Mat& img, int mask_min, int mask_spread) {
  cv::Mat out(img.rows, img.cols, CV_8UC1);
  if (img.channels() == 1) {
    for (int y = 0; y < img.rows; ++y) {
      const uchar* src = img.ptr<uchar>(y);
      uchar* dst = out.ptr<uchar>(y);
      for (int x = 0; x < img.cols; ++x) {
        const int v = src[x];
        dst[x] = (v > mask_min && 0 < mask_spread) ? 255 : 0;
      }
    }
    return out;
  }
  for (int y = 0; y < img.rows; ++y) {
    const uchar* src = img.ptr<uchar>(y);
    uchar* dst = out.ptr<uchar>(y);
    for (int x = 0; x < img.cols; ++x) {
      const int b = src[x * 3 + 0];
      const int g = src[x * 3 + 1];
      const int r = src[x * 3 + 2];
      const int mn = std::min({b, g, r});
      const int mx = std::max({b, g, r});
      dst[x] = (mn > mask_min && (mx - mn) < mask_spread) ? 255 : 0;
    }
  }
  return out;
}

Vision::MatchMap Vision::match_map(const cv::Mat& screen, const TemplateInfo& tpl,
                                   const std::optional<Region>& region) const {
  cv::Mat cropped;
  int ox = 0;
  int oy = 0;
  if (region) {
    const int h = screen.rows;
    const int w = screen.cols;
    const int x1 = std::max(0, (*region)[0]);
    const int y1 = std::max(0, (*region)[1]);
    const int x2 = std::min(w, (*region)[2]);
    const int y2 = std::min(h, (*region)[3]);
    if (x2 <= x1 || y2 <= y1) {
      return MatchMap{};
    }
    cropped = screen(cv::Rect(x1, y1, x2 - x1, y2 - y1));
    ox = x1;
    oy = y1;
  } else {
    cropped = screen;
  }
  const int th = tpl.h;
  const int tw = tpl.w;
  const int ch = cropped.rows;
  const int cw = cropped.cols;
  if (ch == 0 || cw == 0 || th > ch || tw > cw) {
    return MatchMap{cv::Mat(), ox, oy, 0, 0};
  }

  cv::Mat res;
  if (tpl.mode == "white_text") {
    const cv::Mat masked = white_mask(cropped, tpl.mask_min, tpl.mask_spread);
    cv::matchTemplate(masked, tpl.img, res, cv::TM_CCOEFF_NORMED);
  } else if (tpl.gray) {
    cv::Mat gray;
    if (cropped.channels() == 3) {
      cv::cvtColor(cropped, gray, cv::COLOR_BGR2GRAY);
    } else {
      gray = cropped;
    }
    cv::matchTemplate(gray, tpl.img, res, cv::TM_CCOEFF_NORMED);
  } else if (!tpl.mask.empty()) {
    cv::matchTemplate(cropped, tpl.img, res, cv::TM_CCORR_NORMED, tpl.mask);
  } else {
    cv::matchTemplate(cropped, tpl.img, res, cv::TM_CCOEFF_NORMED);
  }
  // nan_to_num(nan=0, posinf=0, neginf=0)
  if (res.type() == CV_32F) {
    for (int y = 0; y < res.rows; ++y) {
      float* p = res.ptr<float>(y);
      for (int x = 0; x < res.cols; ++x) {
        if (!std::isfinite(p[x])) p[x] = 0.0f;
      }
    }
  }
  return MatchMap{res, ox, oy, tw, th};
}

std::optional<Match> Vision::find(const cv::Mat& screen, const std::string& name,
                                  std::optional<double> threshold,
                                  std::optional<Region> region) {
  return find_impl(screen, name, threshold, region, true);
}

std::optional<Match> Vision::find_scaled(const cv::Mat& screen, const std::string& name,
                                        double scale, std::optional<double> threshold,
                                        std::optional<Region> region) {
  const TemplateInfo& base = load(name);
  const double thr = effective_threshold(base, threshold);
  if (!region) region = base.region;

  TemplateInfo tpl = base;
  if (scale > 0.0 && std::abs(scale - 1.0) > 1e-6) {
    const int nw = std::max(1, static_cast<int>(std::lround(base.w * scale)));
    const int nh = std::max(1, static_cast<int>(std::lround(base.h * scale)));
    cv::Mat resized;
    cv::resize(base.img, resized, cv::Size(nw, nh), 0.0, 0.0, cv::INTER_AREA);
    tpl.img = resized;
    if (!base.mask.empty()) {
      cv::Mat mask;
      cv::resize(base.mask, mask, cv::Size(nw, nh), 0.0, 0.0, cv::INTER_NEAREST);
      tpl.mask = mask;
    }
    tpl.w = nw;
    tpl.h = nh;
  }

  const MatchMap mm = match_map(screen, tpl, region);
  if (mm.res.empty()) return std::nullopt;
  double min_val = 0.0;
  double max_val = 0.0;
  cv::Point min_loc;
  cv::Point max_loc;
  cv::minMaxLoc(mm.res, &min_val, &max_val, &min_loc, &max_loc);
  if (max_val < thr) return std::nullopt;
  return Match{name, max_val, mm.ox + max_loc.x, mm.oy + max_loc.y, mm.tw, mm.th};
}

double Vision::glyph_error(const cv::Mat& screen, const std::string& name,
                           std::optional<Region> region) {
  constexpr double kLargeError = 1e9;
  if (screen.empty() || screen.type() != CV_8UC3) return kLargeError;
  const TemplateInfo& tpl = load(name);
  if (tpl.img.empty() || tpl.mask.empty() || tpl.img.type() != CV_8UC3) return kLargeError;
  if (tpl.w > screen.cols || tpl.h > screen.rows) return kLargeError;

  int x1 = 0;
  int y1 = 0;
  int x2 = screen.cols;
  int y2 = screen.rows;
  if (region) {
    x1 = std::max(0, (*region)[0]);
    y1 = std::max(0, (*region)[1]);
    x2 = std::min(screen.cols, (*region)[2]);
    y2 = std::min(screen.rows, (*region)[3]);
  }
  if (x2 <= x1 || y2 <= y1) return kLargeError;
  const cv::Mat crop = screen(cv::Rect(x1, y1, x2 - x1, y2 - y1));
  if (tpl.w > crop.cols || tpl.h > crop.rows) return kLargeError;

  double best = kLargeError;
  const int max_oy = crop.rows - tpl.h;
  const int max_ox = crop.cols - tpl.w;
  for (int oy = 0; oy <= max_oy; ++oy) {
    for (int ox = 0; ox <= max_ox; ++ox) {
      long long sum = 0;
      int count = 0;
      for (int y = 0; y < tpl.h; ++y) {
        const uchar* mp = tpl.mask.ptr<uchar>(y);
        const cv::Vec3b* tp = tpl.img.ptr<cv::Vec3b>(y);
        const cv::Vec3b* sp = crop.ptr<cv::Vec3b>(oy + y) + ox;
        for (int x = 0; x < tpl.w; ++x) {
          if (mp[x] < 128) continue;
          sum += std::abs(static_cast<int>(tp[x][0]) - static_cast<int>(sp[x][0]));
          sum += std::abs(static_cast<int>(tp[x][1]) - static_cast<int>(sp[x][1]));
          sum += std::abs(static_cast<int>(tp[x][2]) - static_cast<int>(sp[x][2]));
          count += 3;
        }
      }
      if (count == 0) continue;
      const double err = static_cast<double>(sum) / static_cast<double>(count);
      if (err < best) best = err;
    }
  }
  return best;
}

std::optional<Match> Vision::find_impl(const cv::Mat& screen, const std::string& name,
                                       std::optional<double> threshold,
                                       std::optional<Region> region, bool use_cache) {
  const TemplateInfo& tpl = load(name);
  const double thr = effective_threshold(tpl, threshold);
  if (!region) region = tpl.region;

  const bool cache_ok = use_cache && optimization_enabled() && !screen.empty();
  std::string key;
  uint64_t gen = 0;
  if (cache_ok) {
    key = make_cache_key(name, thr, region);
    touch_frame(screen);
    std::lock_guard<std::mutex> lock(frame_mutex_);
    const auto& st = *frame_state_;
    auto it = st.find_cache.find(key);
    if (it != st.find_cache.end()) return it->second;
    gen = st.gen;
  }

  const MatchMap mm = match_map(screen, tpl, region);
  std::optional<Match> result;
  if (!mm.res.empty()) {
    double min_val = 0.0;
    double max_val = 0.0;
    cv::Point min_loc;
    cv::Point max_loc;
    cv::minMaxLoc(mm.res, &min_val, &max_val, &min_loc, &max_loc);
    if (max_val >= thr) {
      result = Match{name, max_val, mm.ox + max_loc.x, mm.oy + max_loc.y, mm.tw, mm.th};
    }
  }

  if (cache_ok) {
    std::lock_guard<std::mutex> lock(frame_mutex_);
    auto& st = *frame_state_;
    if (st.valid && st.gen == gen && st.data == screen.data) {
      st.find_cache.emplace(key, result);
    }
  }
  return result;
}

std::optional<Match> Vision::find_any(const cv::Mat& screen, const std::vector<std::string>& names,
                                      std::optional<double> threshold,
                                      std::optional<Region> region) {
  if (names.empty()) return std::nullopt;
  std::vector<std::string> active;
  active.reserve(names.size());
  for (const auto& name : names) {
    if (!exists(name)) continue;
    active.push_back(name);
  }
  if (active.empty()) return std::nullopt;

  const int workers = effective_workers();
  if (!optimization_enabled() || workers <= 1 || active.size() == 1) {
    for (const auto& name : active) {
      auto m = find(screen, name, threshold, region);
      if (m) return m;
    }
    return std::nullopt;
  }

  // Establish the frame identity once before workers touch the cache.
  if (!screen.empty()) touch_frame(screen);

  BatchPool* pool = nullptr;
  {
    std::lock_guard<std::mutex> lock(executor_mutex_);
    if (!pool_ || pool_workers_ != workers) {
      pool_ = std::make_unique<BatchPool>(workers);
      pool_workers_ = workers;
    }
    pool = pool_.get();
  }

  std::vector<std::optional<Match>> results(active.size());
  pool->parallel_for(active.size(), [&](size_t i) {
    results[i] = find_impl(screen, active[i], threshold, region, true);
  });
  // Deterministic priority: first name in input order wins.
  for (auto& r : results) {
    if (r) return r;
  }
  return std::nullopt;
}

std::vector<Match> Vision::find_all(const cv::Mat& screen, const std::string& name,
                                    std::optional<double> threshold,
                                    std::optional<Region> region, int limit, double overlap) {
  std::vector<Match> matches;
  const TemplateInfo& tpl = load(name);
  const double thr = effective_threshold(tpl, threshold);
  if (!region) region = tpl.region;
  const MatchMap mm = match_map(screen, tpl, region);
  if (mm.res.empty()) return matches;

  struct Candidate {
    double score;
    int x;
    int y;
  };
  std::vector<Candidate> candidates;
  for (int y = 0; y < mm.res.rows; ++y) {
    const float* row = mm.res.ptr<float>(y);
    for (int x = 0; x < mm.res.cols; ++x) {
      const double score = static_cast<double>(row[x]);
      if (score >= thr) candidates.push_back(Candidate{score, x, y});
    }
  }
  if (candidates.empty()) return matches;
  std::stable_sort(candidates.begin(), candidates.end(),
                   [](const Candidate& a, const Candidate& b) { return a.score > b.score; });

  for (const auto& c : candidates) {
    const Match cand{name, c.score, c.x + mm.ox, c.y + mm.oy, mm.tw, mm.th};
    bool overlapped = false;
    for (const auto& m : matches) {
      if (match_overlap(cand, m) > overlap) {
        overlapped = true;
        break;
      }
    }
    if (overlapped) continue;
    matches.push_back(cand);
    if (static_cast<int>(matches.size()) >= limit) break;
  }
  return matches;
}

std::pair<std::optional<Match>, cv::Mat> Vision::wait_for(const GrabFn& grab, const std::string& name,
                                                          double timeout, double interval,
                                                          std::optional<double> threshold,
                                                          std::optional<Region> region) {
  const double deadline = now_sec() + std::max(0.0, timeout);
  for (;;) {
    cv::Mat screen = grab();
    auto m = find(screen, name, threshold, region);
    if (m || now_sec() >= deadline) {
      return {m, screen};
    }
    sleep_seconds(interval);
  }
}

}  // namespace hail_hydra
