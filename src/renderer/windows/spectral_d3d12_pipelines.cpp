#include "spectral_d3d12_pipelines.hpp"
#include "spectral_kernels_dxil.hpp"

#include <array>
#include <cstdio>
#include <limits>

namespace vecto::renderer::spectral {
bool spectral_d3d12_ok(HRESULT result, const char* operation) noexcept {
  if (SUCCEEDED(result)) return true;
  std::fprintf(stderr, "Spectral Refraction D3D12: %s failed (HRESULT 0x%08lx).\n",
      operation, static_cast<unsigned long>(result));
  return false;
}
bool spectral_d3d12_error(const char* message) noexcept {
  std::fprintf(stderr, "Spectral Refraction D3D12: %s.\n", message);
  return false;
}

bool D3D12SpectralPipelines::initialize(ID3D12Device& device) {
  D3D12_FEATURE_DATA_D3D12_OPTIONS options{};
  if (!spectral_d3d12_ok(device.CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options)),
          "query FP64 capability")) return false;
  if (!options.DoublePrecisionFloatShaderOps)
    return spectral_d3d12_error("unsupported GPU: DoublePrecisionFloatShaderOps is required; FP32 fallback is disabled");
  D3D12_FEATURE_DATA_SHADER_MODEL model{D3D_SHADER_MODEL_6_0};
  if (FAILED(device.CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &model, sizeof(model))) ||
      model.HighestShaderModel < D3D_SHADER_MODEL_6_0)
    return spectral_d3d12_error("unsupported driver: Shader Model 6.0 / DXIL is required");
  D3D12_FEATURE_DATA_FORMAT_SUPPORT format{kSpectralFormat, D3D12_FORMAT_SUPPORT1_NONE, D3D12_FORMAT_SUPPORT2_NONE};
  constexpr auto required = D3D12_FORMAT_SUPPORT1_TEXTURE2D | D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE |
      D3D12_FORMAT_SUPPORT1_SHADER_LOAD | D3D12_FORMAT_SUPPORT1_RENDER_TARGET | D3D12_FORMAT_SUPPORT1_BLENDABLE;
  if (FAILED(device.CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &format, sizeof(format))) ||
      (format.Support1 & required) != required)
    return spectral_d3d12_error("unsupported GPU: F16 linear-RGBA sampling and render-target blending are required");

  std::array<D3D12_ROOT_PARAMETER, 10> parameters{};
  parameters[kSpectralDispatchRoot].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
  parameters[kSpectralDispatchRoot].Constants = {0, 0, 4};
  D3D12_DESCRIPTOR_RANGE texture{};
  texture.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
  texture.NumDescriptors = 1;
  texture.BaseShaderRegister = 7;
  for (UINT binding = 0; binding < 9; ++binding) {
    auto& parameter = parameters[spectral_binding_root(binding)];
    parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    if (binding == 7) {
      parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
      parameter.DescriptorTable = {1, &texture};
    } else {
      const bool writable = binding == 2 || binding == 3 || binding == 6 || binding == 8;
      parameter.ParameterType = writable ? D3D12_ROOT_PARAMETER_TYPE_UAV : D3D12_ROOT_PARAMETER_TYPE_SRV;
      parameter.Descriptor = {binding, 0};
    }
  }
  D3D12_STATIC_SAMPLER_DESC sampler{};
  sampler.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
  sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
  sampler.MaxAnisotropy = 1;
  sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
  sampler.BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
  sampler.ShaderRegister = 7;
  sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
  D3D12_ROOT_SIGNATURE_DESC signature{};
  signature.NumParameters = static_cast<UINT>(parameters.size());
  signature.pParameters = parameters.data();
  signature.NumStaticSamplers = 1;
  signature.pStaticSamplers = &sampler;
  Microsoft::WRL::ComPtr<ID3DBlob> bytes, errors;
  if (!spectral_d3d12_ok(D3D12SerializeRootSignature(&signature, D3D_ROOT_SIGNATURE_VERSION_1, &bytes, &errors),
          "serialize optical root signature") ||
      !spectral_d3d12_ok(device.CreateRootSignature(0, bytes->GetBufferPointer(), bytes->GetBufferSize(),
          IID_PPV_ARGS(&root)), "create optical root signature")) return false;

  const auto compute = spectral_trace_dxil();
  D3D12_COMPUTE_PIPELINE_STATE_DESC transport{};
  transport.pRootSignature = root.Get();
  transport.CS = {compute.data(), compute.size_bytes()};
  if (!spectral_d3d12_ok(device.CreateComputePipelineState(&transport, IID_PPV_ARGS(&trace)),
          "create FP64 analytic/alpha transport pipeline")) return false;

  const auto vertex = spectral_vertex_dxil(), fragment = spectral_fragment_dxil();
  D3D12_GRAPHICS_PIPELINE_STATE_DESC graphics{};
  graphics.pRootSignature = root.Get();
  graphics.VS = {vertex.data(), vertex.size_bytes()};
  graphics.PS = {fragment.data(), fragment.size_bytes()};
  auto& blend = graphics.BlendState.RenderTarget[0];
  blend.BlendEnable = TRUE;
  blend.SrcBlend = blend.DestBlend = D3D12_BLEND_ONE;
  blend.BlendOp = D3D12_BLEND_OP_ADD;
  blend.SrcBlendAlpha = blend.DestBlendAlpha = D3D12_BLEND_ONE;
  blend.BlendOpAlpha = D3D12_BLEND_OP_MAX; // Shader writes alpha 1; HDR RGB remains additive.
  blend.LogicOp = D3D12_LOGIC_OP_NOOP;
  blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
  graphics.SampleMask = std::numeric_limits<UINT>::max();
  graphics.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
  graphics.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
  graphics.RasterizerState.DepthClipEnable = TRUE;
  graphics.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
  graphics.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
  graphics.DepthStencilState.FrontFace = {D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP,
      D3D12_STENCIL_OP_KEEP, D3D12_COMPARISON_FUNC_ALWAYS};
  graphics.DepthStencilState.BackFace = graphics.DepthStencilState.FrontFace;
  graphics.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  graphics.NumRenderTargets = 1;
  graphics.RTVFormats[0] = kSpectralFormat;
  graphics.SampleDesc.Count = 1;
  return spectral_d3d12_ok(device.CreateGraphicsPipelineState(&graphics, IID_PPV_ARGS(&beam)),
      "create filled spectral beam pipeline");
}
}
