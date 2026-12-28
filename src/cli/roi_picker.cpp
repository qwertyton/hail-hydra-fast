#include "cli/roi_picker.h"

#include <windows.h>

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace hail_hydra {

namespace {

constexpr wchar_t kPickerClass[] = L"HailHydraRoiPicker";

struct PickerState {
  cv::Mat bgra;  // scaled preview
  int win_w = 0;
  int win_h = 0;
  int img_w = 0;
  int img_h = 0;
  double scale = 1.0;
  bool dragging = false;
  POINT start_pt{};  // client pixels
  POINT cur_pt{};
  bool has_selection = false;
  bool accepted = false;
  bool cancelled = false;
};

PickerState* g_state = nullptr;

void draw_overlay(HDC hdc, const PickerState* st) {
  if (!st->has_selection && !st->dragging) return;
  const int x1 = std::min(st->start_pt.x, st->cur_pt.x);
  const int y1 = std::min(st->start_pt.y, st->cur_pt.y);
  const int x2 = std::max(st->start_pt.x, st->cur_pt.x);
  const int y2 = std::max(st->start_pt.y, st->cur_pt.y);
  HPEN pen = CreatePen(PS_SOLID, 2, RGB(0, 220, 0));
  HGDIOBJ old_pen = SelectObject(hdc, pen);
  HGDIOBJ old_brush = SelectObject(hdc, GetStockObject(NULL_BRUSH));
  Rectangle(hdc, x1, y1, x2, y2);
  SelectObject(hdc, old_pen);
  SelectObject(hdc, old_brush);
  DeleteObject(pen);
}

LRESULT CALLBACK picker_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  PickerState* st = g_state;
  switch (msg) {
    case WM_PAINT: {
      PAINTSTRUCT ps{};
      HDC hdc = BeginPaint(hwnd, &ps);
      if (st != nullptr && !st->bgra.empty()) {
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = st->bgra.cols;
        bmi.bmiHeader.biHeight = -st->bgra.rows;  // top-down
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        SetStretchBltMode(hdc, HALFTONE);
        StretchDIBits(hdc, 0, 0, st->win_w, st->win_h, 0, 0, st->bgra.cols, st->bgra.rows,
                      st->bgra.data, &bmi, DIB_RGB_COLORS, SRCCOPY);
        draw_overlay(hdc, st);
      }
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_LBUTTONDOWN:
      if (st != nullptr) {
        SetCapture(hwnd);
        st->dragging = true;
        st->start_pt = {static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))};
        st->cur_pt = st->start_pt;
        st->has_selection = true;
        InvalidateRect(hwnd, nullptr, TRUE);
      }
      return 0;
    case WM_MOUSEMOVE:
      if (st != nullptr && st->dragging) {
        st->cur_pt = {static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))};
        InvalidateRect(hwnd, nullptr, TRUE);
      }
      return 0;
    case WM_LBUTTONUP:
      if (st != nullptr && st->dragging) {
        st->dragging = false;
        ReleaseCapture();
        st->cur_pt = {static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))};
        InvalidateRect(hwnd, nullptr, TRUE);
      }
      return 0;
    case WM_KEYDOWN:
      if (st != nullptr) {
        if (wparam == VK_RETURN) {
          st->accepted = true;
          DestroyWindow(hwnd);
        } else if (wparam == VK_ESCAPE || wparam == 'C') {
          st->cancelled = true;
          DestroyWindow(hwnd);
        }
      }
      return 0;
    case WM_CLOSE:
      if (st != nullptr) st->cancelled = true;
      DestroyWindow(hwnd);
      return 0;
    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;
    default:
      return DefWindowProcW(hwnd, msg, wparam, lparam);
  }
}

int clamp_int(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

}  // namespace

std::optional<RoiRect> pick_roi_interactive(const cv::Mat& image, std::string* error) {
  if (image.empty() || image.type() != CV_8UC3) {
    if (error) *error = "ภาพไม่ถูกต้องสำหรับการเลือก ROI";
    return std::nullopt;
  }
  const HWND console_hwnd = GetConsoleWindow();
  const bool has_console = console_hwnd != nullptr && IsWindowVisible(console_hwnd) &&
                           GetFileType(GetStdHandle(STD_INPUT_HANDLE)) == FILE_TYPE_CHAR;
  if (!has_console) {
    if (error) *error = "ไม่มีหน้าจอ interactive สำหรับเลือก ROI — ระบุ --roi x y w h แทน";
    return std::nullopt;
  }

  const int img_w = image.cols;
  const int img_h = image.rows;
  const double scale = std::min(1.0, 1280.0 / std::max(1, img_w));
  const int win_w = std::max(1, static_cast<int>(img_w * scale));
  const int win_h = std::max(1, static_cast<int>(img_h * scale));

  PickerState st;
  st.win_w = win_w;
  st.win_h = win_h;
  st.img_w = img_w;
  st.img_h = img_h;
  st.scale = scale;
  cv::Mat scaled;
  if (win_w != img_w || win_h != img_h) {
    cv::resize(image, scaled, cv::Size(win_w, win_h), 0, 0, cv::INTER_AREA);
  } else {
    scaled = image;
  }
  cv::cvtColor(scaled, st.bgra, cv::COLOR_BGR2BGRA);

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = picker_proc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
  wc.lpszClassName = kPickerClass;
  RegisterClassExW(&wc);

  DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
  RECT rect{0, 0, win_w, win_h};
  AdjustWindowRectEx(&rect, style, FALSE, 0);
  g_state = &st;
  HWND hwnd = CreateWindowExW(WS_EX_TOPMOST, kPickerClass,
                              L"Pick template - ENTER = save, C = cancel", style, CW_USEDEFAULT,
                              CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top,
                              nullptr, nullptr, wc.hInstance, nullptr);
  if (hwnd == nullptr) {
    g_state = nullptr;
    if (error) *error = "เปิดหน้าต่างเลือก ROI ไม่ได้ — ระบุ --roi x y w h แทน";
    return std::nullopt;
  }
  ShowWindow(hwnd, SW_SHOWNORMAL);
  UpdateWindow(hwnd);
  SetForegroundWindow(hwnd);
  SetFocus(hwnd);

  MSG msg{};
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  g_state = nullptr;
  if (!st.accepted || st.cancelled) return std::nullopt;

  const int cx1 = clamp_int(std::min(st.start_pt.x, st.cur_pt.x), 0, win_w);
  const int cy1 = clamp_int(std::min(st.start_pt.y, st.cur_pt.y), 0, win_h);
  const int cx2 = clamp_int(std::max(st.start_pt.x, st.cur_pt.x), 0, win_w);
  const int cy2 = clamp_int(std::max(st.start_pt.y, st.cur_pt.y), 0, win_h);
  const int x = clamp_int(static_cast<int>(std::lround(cx1 / scale)), 0, img_w);
  const int y = clamp_int(static_cast<int>(std::lround(cy1 / scale)), 0, img_h);
  const int x2 = clamp_int(static_cast<int>(std::lround(cx2 / scale)), 0, img_w);
  const int y2 = clamp_int(static_cast<int>(std::lround(cy2 / scale)), 0, img_h);
  RoiRect roi;
  roi.x = x;
  roi.y = y;
  roi.w = x2 - x;
  roi.h = y2 - y;
  return roi;
}

}  // namespace hail_hydra
