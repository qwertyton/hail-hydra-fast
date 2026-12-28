#include "gui/d3d11.h"

#include "core/imgio.h"

#include <opencv2/imgcodecs.hpp>

#include <vector>

namespace hail_hydra {
namespace gui {

bool D3D11Renderer::init(HWND hwnd) {
  DXGI_SWAP_CHAIN_DESC sd{};
  sd.BufferCount = 2;
  sd.BufferDesc.Width = 0;
  sd.BufferDesc.Height = 0;
  sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  sd.BufferDesc.RefreshRate.Numerator = 60;
  sd.BufferDesc.RefreshRate.Denominator = 1;
  sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  sd.OutputWindow = hwnd;
  sd.SampleDesc.Count = 1;
  sd.SampleDesc.Quality = 0;
  sd.Windowed = TRUE;
  sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

  UINT create_flags = 0;
  D3D_FEATURE_LEVEL feature_level = D3D_FEATURE_LEVEL_11_0;
  const D3D_FEATURE_LEVEL levels[2] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
  const HRESULT res = D3D11CreateDeviceAndSwapChain(
      nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, create_flags, levels, 2, D3D11_SDK_VERSION,
      &sd, swap_chain_.GetAddressOf(), device_.GetAddressOf(), &feature_level,
      context_.GetAddressOf());
  if (FAILED(res)) return false;
  if (!create_render_target()) return false;
  return true;
}

bool D3D11Renderer::create_render_target() {
  if (!swap_chain_ || !device_) return false;
  Microsoft::WRL::ComPtr<ID3D11Texture2D> back_buffer;
  if (FAILED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(back_buffer.GetAddressOf())))) return false;
  if (FAILED(device_->CreateRenderTargetView(back_buffer.Get(), nullptr,
                                             render_target_.GetAddressOf()))) {
    return false;
  }
  return true;
}

void D3D11Renderer::cleanup_render_target() { render_target_.Reset(); }

void D3D11Renderer::on_resize(UINT width, UINT height) {
  if (width == 0 || height == 0) return;
  resize_width_ = width;
  resize_height_ = height;
  resize_pending_ = true;
}

bool D3D11Renderer::prepare_frame() {
  if (resize_pending_ && swap_chain_) {
    resize_pending_ = false;
    cleanup_render_target();
    if (FAILED(swap_chain_->ResizeBuffers(0, resize_width_, resize_height_, DXGI_FORMAT_UNKNOWN,
                                          0))) {
      return false;
    }
    if (!create_render_target()) return false;
  }
  if (!render_target_ || !context_) return false;
  ID3D11RenderTargetView* rtv = render_target_.Get();
  context_->OMSetRenderTargets(1, &rtv, nullptr);
  const float clear_color[4] = {30.0f / 255.0f, 31.0f / 255.0f, 34.0f / 255.0f, 1.0f};
  context_->ClearRenderTargetView(rtv, clear_color);
  return true;
}

void D3D11Renderer::present() {
  if (swap_chain_) swap_chain_->Present(1, 0);
}

void D3D11Renderer::shutdown() {
  cleanup_render_target();
  swap_chain_.Reset();
  context_.Reset();
  device_.Reset();
}

// ------------------------------------------------------------------ Texture

void Texture::release() {
  srv_.Reset();
  texture_.Reset();
  width_ = 0;
  height_ = 0;
}

ImTextureID Texture::id() const {
  return static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(srv_.Get()));
}

bool Texture::update_rgba(ID3D11Device* device, ID3D11DeviceContext* context,
                          const unsigned char* rgba, int width, int height) {
  if (device == nullptr || context == nullptr || rgba == nullptr || width <= 0 || height <= 0) {
    return false;
  }
  if (!texture_ || width_ != width || height_ != height) {
    release();
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(width);
    desc.Height = static_cast<UINT>(height);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    desc.CPUAccessFlags = 0;
    desc.MiscFlags = 0;
    if (FAILED(device->CreateTexture2D(&desc, nullptr, texture_.GetAddressOf()))) {
      release();
      return false;
    }
    D3D11_SHADER_RESOURCE_VIEW_DESC srv_desc{};
    srv_desc.Format = desc.Format;
    srv_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srv_desc.Texture2D.MostDetailedMip = 0;
    srv_desc.Texture2D.MipLevels = 1;
    if (FAILED(device->CreateShaderResourceView(texture_.Get(), &srv_desc,
                                                srv_.GetAddressOf()))) {
      release();
      return false;
    }
    width_ = width;
    height_ = height;
  }
  context->UpdateSubresource(texture_.Get(), 0, nullptr, rgba,
                             static_cast<UINT>(width * 4), 0);
  return true;
}

bool Texture::update_mat(ID3D11Device* device, ID3D11DeviceContext* context,
                         const cv::Mat& mat) {
  if (mat.empty()) return false;
  if (mat.depth() != CV_8U) return false;
  const int w = mat.cols;
  const int h = mat.rows;
  std::vector<unsigned char> rgba(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
  if (mat.channels() == 3) {
    for (int y = 0; y < h; ++y) {
      const unsigned char* src = mat.ptr<unsigned char>(y);
      unsigned char* dst = rgba.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4;
      for (int x = 0; x < w; ++x) {
        dst[x * 4 + 0] = src[x * 3 + 2];
        dst[x * 4 + 1] = src[x * 3 + 1];
        dst[x * 4 + 2] = src[x * 3 + 0];
        dst[x * 4 + 3] = 255;
      }
    }
  } else if (mat.channels() == 4) {
    for (int y = 0; y < h; ++y) {
      const unsigned char* src = mat.ptr<unsigned char>(y);
      unsigned char* dst = rgba.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4;
      for (int x = 0; x < w; ++x) {
        dst[x * 4 + 0] = src[x * 4 + 2];
        dst[x * 4 + 1] = src[x * 4 + 1];
        dst[x * 4 + 2] = src[x * 4 + 0];
        dst[x * 4 + 3] = src[x * 4 + 3];
      }
    }
  } else if (mat.channels() == 1) {
    for (int y = 0; y < h; ++y) {
      const unsigned char* src = mat.ptr<unsigned char>(y);
      unsigned char* dst = rgba.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4;
      for (int x = 0; x < w; ++x) {
        const unsigned char g = src[x];
        dst[x * 4 + 0] = g;
        dst[x * 4 + 1] = g;
        dst[x * 4 + 2] = g;
        dst[x * 4 + 3] = 255;
      }
    }
  } else {
    return false;
  }
  return update_rgba(device, context, rgba.data(), w, h);
}

bool Texture::load_file(ID3D11Device* device, ID3D11DeviceContext* context,
                        const std::filesystem::path& path) {
  auto loaded = imread_unicode(path, cv::IMREAD_UNCHANGED);
  if (!loaded || loaded->empty()) return false;
  return update_mat(device, context, *loaded);
}

}  // namespace gui
}  // namespace hail_hydra
