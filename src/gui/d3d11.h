#pragma once

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <imgui.h>

#include <opencv2/core/mat.hpp>

#include <filesystem>

namespace hail_hydra {
namespace gui {

class D3D11Renderer {
 public:
  bool init(HWND hwnd);
  void shutdown();
  void on_resize(UINT width, UINT height);
  bool prepare_frame();
  void present();
  ID3D11Device* device() const { return device_.Get(); }
  ID3D11DeviceContext* context() const { return context_.Get(); }

 private:
  bool create_render_target();
  void cleanup_render_target();

  Microsoft::WRL::ComPtr<ID3D11Device> device_;
  Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
  Microsoft::WRL::ComPtr<IDXGISwapChain> swap_chain_;
  Microsoft::WRL::ComPtr<ID3D11RenderTargetView> render_target_;
  UINT resize_width_ = 0;
  UINT resize_height_ = 0;
  bool resize_pending_ = false;
};

// Simple RGBA texture wrapper used for the preview image and harvest icons.
class Texture {
 public:
  Texture() = default;
  ~Texture() { release(); }
  Texture(const Texture&) = delete;
  Texture& operator=(const Texture&) = delete;

  void release();
  bool valid() const { return srv_ != nullptr; }
  int width() const { return width_; }
  int height() const { return height_; }
  ImTextureID id() const;

  bool update_rgba(ID3D11Device* device, ID3D11DeviceContext* context,
                   const unsigned char* rgba, int width, int height);
  bool update_mat(ID3D11Device* device, ID3D11DeviceContext* context, const cv::Mat& mat);
  bool load_file(ID3D11Device* device, ID3D11DeviceContext* context,
                 const std::filesystem::path& path);

 private:
  Microsoft::WRL::ComPtr<ID3D11Texture2D> texture_;
  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_;
  int width_ = 0;
  int height_ = 0;
};

}  // namespace gui
}  // namespace hail_hydra
