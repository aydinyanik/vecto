#pragma once

#include "gpu_submission_lifecycle.hpp"
#include "../scene_damage_planner.hpp"
#include "../skia_artwork_tiles.hpp"
#include "../retained_scope_identities.hpp"
#include "waitable_handle.hpp"
#include "../skia_scene_draw.hpp"
#include "../motion_path_scene_reuse.hpp"
#include "../skia_color_sample_readback.hpp"
#include "vecto/application/composition_proof.hpp"

#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrBackendSurface.h"

#include <algorithm>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

namespace vecto::renderer::windows::detail {

inline std::uint64_t pack_luid(LUID luid) noexcept {
  return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(luid.HighPart)) << 32U) |
         static_cast<std::uint32_t>(luid.LowPart);
}

inline std::string hresult_message(const char* operation, HRESULT result) {
  char buffer[160]{};
  std::snprintf(buffer, sizeof(buffer), "%s failed (HRESULT 0x%08lX)", operation,
                static_cast<unsigned long>(result));
  return buffer;
}

struct Generation final {
  std::uint64_t id{};
  application::PhysicalSize size{};
  GpuSubmissionLifecycle submission;
  Microsoft::WRL::ComPtr<IDXGISwapChain3> swap_chain;
  std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> buffers;
  std::vector<GrBackendRenderTarget> targets;
  std::vector<sk_sp<SkSurface>> surfaces;
  EventHandle present_slot;
#ifdef VECTO_PRODUCT_SCENE
  std::vector<sk_sp<SkSurface>> working_surfaces;
  SceneDamagePlanner damage_planner;
#endif
};

}  // namespace vecto::renderer::windows::detail
