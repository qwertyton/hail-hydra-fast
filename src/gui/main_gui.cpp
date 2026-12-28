// hail-hydra-gui.exe — Win32 GUI entry point.
// Phase 0 skeleton: minimal Win32 window titled "Hail Hydra".
// ImGui + D3D11 GUI tabs land in Phase 5.

#include "core/version.h"

#include <windows.h>

#include <imgui.h>

#include <string>

namespace {

constexpr wchar_t kWindowClass[] = L"HailHydraMainWindow";

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  switch (msg) {
    case WM_CLOSE:
      DestroyWindow(hwnd);
      return 0;
    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;
    case WM_PAINT: {
      PAINTSTRUCT ps{};
      HDC hdc = BeginPaint(hwnd, &ps);
      FillRect(hdc, &ps.rcPaint, reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1));
      EndPaint(hwnd, &ps);
      return 0;
    }
    default:
      return DefWindowProcW(hwnd, msg, wparam, lparam);
  }
}

}  // namespace

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int show_cmd) {
  ImGui::CreateContext();

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = wnd_proc;
  wc.hInstance = instance;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = kWindowClass;
  RegisterClassExW(&wc);

  std::wstring title = L"Hail Hydra";
  HWND hwnd = CreateWindowExW(
      0, kWindowClass, title.c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
      1200, 800, nullptr, nullptr, instance, nullptr);
  if (hwnd != nullptr) {
    ShowWindow(hwnd, show_cmd);
    UpdateWindow(hwnd);
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
  }

  ImGui::DestroyContext();
  return 0;
}
