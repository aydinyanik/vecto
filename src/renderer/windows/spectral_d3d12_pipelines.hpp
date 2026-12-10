#pragma once

#include <d3d12.h>
#include <wrl/client.h>

namespace vecto::renderer::spectral {
// Root 0 is Dispatch (b0, four DWORDs); root 1 + binding preserves the shared
// storage/texture binding numbers, including the t7 descriptor table and s7.
inline constexpr UINT kSpectralDispatchRoot = 0;
inline constexpr UINT spectral_binding_root(UINT binding) noexcept { return 1 + binding; }
inline constexpr DXGI_FORMAT kSpectralFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;

struct D3D12SpectralPipelines final {
  Microsoft::WRL::ComPtr<ID3D12RootSignature> root;
  Microsoft::WRL::ComPtr<ID3D12PipelineState> trace, beam;
  [[nodiscard]] bool initialize(ID3D12Device&);
};
[[nodiscard]] bool spectral_d3d12_ok(HRESULT, const char* operation) noexcept;
[[nodiscard]] bool spectral_d3d12_error(const char* message) noexcept;
}
