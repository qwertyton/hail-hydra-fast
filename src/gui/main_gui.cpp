// hail-hydra-gui.exe — Win32 + Direct3D 11 + Dear ImGui GUI entry point.

#include "core/paths.h"
#include "core/utf8.h"
#include "gui/app.h"
#include "gui/d3d11.h"
#include "gui/font.h"
#include "gui/gui_core.h"
#include "gui/settings_form.h"

#include <windows.h>
#include <dwmapi.h>
#include <shobjidl.h>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <opencv2/core/utility.hpp>

#include <cstdlib>
#include <memory>
#include <string>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hwnd, UINT msg, WPARAM wparam,
                                                             LPARAM lparam);

namespace {

constexpr wchar_t kWindowClass[] = L"HailHydraMainWindow";
hail_hydra::gui::GuiApp* g_app = nullptr;
hail_hydra::gui::D3D11Renderer* g_renderer = nullptr;
bool g_imgui_ready = false;

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  if (g_imgui_ready && ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam)) return 0;
  switch (msg) {
    case WM_GETMINMAXINFO: {
      auto* mmi = reinterpret_cast<MINMAXINFO*>(lparam);
      mmi->ptMinTrackSize.x = 960;
      mmi->ptMinTrackSize.y = 680;
      return 0;
    }
    case WM_SIZE:
      if (g_renderer != nullptr && wparam != SIZE_MINIMIZED) {
        g_renderer->on_resize(LOWORD(lparam), HIWORD(lparam));
      }
      return 0;
    case WM_SYSCOMMAND:
      if ((wparam & 0xFFF0) == SC_KEYMENU) return 0;  // disable ALT application menu
      break;
    case WM_CLOSE:
      if (g_app != nullptr) {
        g_app->request_close();
        return 0;
      }
      DestroyWindow(hwnd);
      return 0;
    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd, msg, wparam, lparam);
}

}  // namespace

namespace hail_hydra {
namespace gui {

void apply_dark_titlebar_window(HWND hwnd) {
  const int value = 1;
  for (const DWORD attr : {20u, 19u}) {  // 20 = Win11/newer Win10, 19 = older builds
    if (DwmSetWindowAttribute(hwnd, attr, &value, sizeof(value)) == S_OK) break;
  }
}

}  // namespace gui
}  // namespace hail_hydra

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int show_cmd) {
  using namespace hail_hydra;
  using namespace hail_hydra::gui;

  // Multi-instance budget: keep OpenCV's internal parallel_for serial so the
  // only matching threads are Vision's configured match_threads pool.
  cv::setNumThreads(1);

  ImGui_ImplWin32_EnableDpiAwareness();
  SetCurrentProcessExplicitAppUserModelID(L"HailHydra.RagnarokBot.GUI");

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.style = CS_CLASSDC;
  wc.lpfnWndProc = wnd_proc;
  wc.hInstance = instance;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hbrBackground = nullptr;
  wc.lpszClassName = kWindowClass;
  RegisterClassExW(&wc);

  HDC screen_dc = GetDC(nullptr);
  const int dpi = GetDeviceCaps(screen_dc, LOGPIXELSX);
  ReleaseDC(nullptr, screen_dc);
  float dpi_scale = static_cast<float>(dpi) / 96.0f;
  if (dpi_scale < 1.0f) dpi_scale = 1.0f;
  const int win_w = static_cast<int>(1200.0f * dpi_scale);
  const int win_h = static_cast<int>(800.0f * dpi_scale);

  HWND hwnd = CreateWindowExW(0, kWindowClass, L"Hail Hydra", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                              CW_USEDEFAULT, win_w, win_h, nullptr, nullptr, instance, nullptr);
  if (hwnd == nullptr) {
    UnregisterClassW(kWindowClass, instance);
    return 1;
  }

  HICON icon_big = nullptr;
  HICON icon_small = nullptr;
  bool own_icon_big = false;
  bool own_icon_small = false;
  const auto ico_path = asset_path("icon_hz.ico");
  if (!ico_path.empty()) {
    icon_big = static_cast<HICON>(LoadImageW(nullptr, ico_path.wstring().c_str(), IMAGE_ICON,
                                            GetSystemMetrics(SM_CXICON),
                                            GetSystemMetrics(SM_CYICON), LR_LOADFROMFILE));
    own_icon_big = icon_big != nullptr;
    icon_small = static_cast<HICON>(LoadImageW(nullptr, ico_path.wstring().c_str(), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON),
                                               GetSystemMetrics(SM_CYSMICON), LR_LOADFROMFILE));
    own_icon_small = icon_small != nullptr;
  }
  if (icon_big == nullptr) icon_big = LoadIconW(nullptr, IDI_APPLICATION);
  if (icon_small == nullptr) icon_small = LoadIconW(nullptr, IDI_APPLICATION);
  SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon_big));
  SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon_small));
  apply_dark_titlebar_window(hwnd);

  D3D11Renderer renderer;
  if (!renderer.init(hwnd)) {
    MessageBoxW(hwnd, L"สร้าง Direct3D 11 ไม่สำเร็จ", L"Hail Hydra", MB_OK | MB_ICONERROR);
    DestroyWindow(hwnd);
    UnregisterClassW(kWindowClass, instance);
    return 1;
  }

  Win32Dialogs dialogs;
  dialogs.hwnd = hwnd;
  std::shared_ptr<GuiCore> core;
  try {
    core = std::make_shared<GuiCore>(dialogs);
  } catch (const std::exception& e) {
    const std::wstring message =
        utf8_to_wide(std::string("เริ่มโปรแกรมไม่สำเร็จ\n") + e.what());
    MessageBoxW(hwnd, message.c_str(), L"Hail Hydra", MB_OK | MB_ICONERROR);
    renderer.shutdown();
    DestroyWindow(hwnd);
    UnregisterClassW(kWindowClass, instance);
    return 1;
  }

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  apply_gui_style(dpi_scale);
  const FontLoadResult font = load_gui_font(io, 18.0f * dpi_scale);
  ImGui_ImplWin32_Init(hwnd);
  ImGui_ImplDX11_Init(renderer.device(), renderer.context());
  g_imgui_ready = true;

  GuiApp app(hwnd, renderer, dialogs, core, font.warning);
  app.init();
  g_app = &app;
  g_renderer = &renderer;
  {
    const std::wstring title =
        L"Hail Hydra - Instance " + std::to_wstring(static_cast<long long>(core->instance()));
    SetWindowTextW(hwnd, title.c_str());
  }

  ShowWindow(hwnd, show_cmd);
  UpdateWindow(hwnd);
  apply_dark_titlebar_window(hwnd);

  bool quit_by_message = false;
  while (!app.should_quit()) {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
      if (msg.message == WM_QUIT) {
        quit_by_message = true;
        break;
      }
    }
    if (quit_by_message || app.should_quit()) break;
    if (IsIconic(hwnd)) {
      // Minimized windows don't need to render; keep CPU/GPU free for other instances.
      Sleep(50);
      continue;
    }
    if (!renderer.prepare_frame()) {
      Sleep(10);
      continue;
    }
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    app.frame();
    ImGui::Render();
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    renderer.present();
  }

  app.shutdown_final();
  const bool leaked_threads = app.threads_detached();
  g_imgui_ready = false;
  g_app = nullptr;
  g_renderer = nullptr;
  ImGui_ImplDX11_Shutdown();
  ImGui_ImplWin32_Shutdown();
  ImGui::DestroyContext();
  renderer.shutdown();
  if (own_icon_big) DestroyIcon(icon_big);
  if (own_icon_small) DestroyIcon(icon_small);
  DestroyWindow(hwnd);
  UnregisterClassW(kWindowClass, instance);
  if (leaked_threads) std::_Exit(0);
  return 0;
}
