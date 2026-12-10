#pragma once
#include "vecto/core/output_intent.hpp"
#include "vecto/image_io/image_io.hpp"
#include "vecto/image_io/stream_output.hpp"
#include "vecto/core/resource_budget.hpp"

namespace vecto::application {
struct EncodedOutput final {
  core::ResourceBudget::Lease memory;
  std::vector<std::uint8_t> bytes;
  image_io::DecodedImage verified;
  double encode_ms{}, verify_ms{};
  std::uint64_t file_bytes{};
};
// Worker-only shared still/preview codec path. Takes ownership of staging and
// releases it before allocating verification pixels. JPEG matte is the resolved opaque
// background in straight linear sRGB; even fractional border coverage is matted.
[[nodiscard]] EncodedOutput encode_output(std::uint32_t width, std::uint32_t height,
    std::vector<color::Pixel> pixels, const core::RasterExportPreset& preset,
    core::Color resolved_background, std::stop_token stop = {},
    core::OutputColorProfile profile = core::ColorProfile::srgb,
    const core::ResourceBudget* budget = nullptr);
// Final worker path: writes only the caller-owned staging file. No full-frame
// encoded/decoded CPU buffers. Result.bytes is empty; verified is a bounded preview.
// `description` (PNG/JPEG/EXR/RGB TIFF ImageDescription): render provenance, e.g. the
// path tracer's backend and samples; empty writes none. `values`: a Data channel file
// (procedural-materials.md 11), its numbers written with no color transform (sRGB profile).
[[nodiscard]] EncodedOutput encode_output_file(const std::filesystem::path&,
    std::uint32_t width,std::uint32_t height,const core::RasterExportPreset&,
    core::Color resolved_background,const image_io::OutputRowProducer&,std::stop_token = {},
    std::function<void()> verifying = {}, double resolution_ppi = 96.0,
    core::OutputColorProfile profile = core::ColorProfile::srgb, std::string description = {},
    bool values = false);
} // namespace vecto::application
