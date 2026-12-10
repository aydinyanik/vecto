#pragma once
#include "vecto/core/output_intent.hpp"
#include "vecto/image_io/image_io.hpp"
#include <filesystem>

namespace vecto::application {
// Native adapter owns only its verifier child. Cancellation never touches other
// processes and returns no preview/publication from an incomplete decode.
[[nodiscard]] image_io::DecodedImage verify_output_in_process(const std::filesystem::path&,
    std::uint32_t width,std::uint32_t height,const core::RasterExportPreset&,std::stop_token,
    core::OutputColorProfile profile=core::ColorProfile::srgb);
} // namespace vecto::application
