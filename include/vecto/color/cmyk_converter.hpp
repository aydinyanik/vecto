#pragma once
// ICC-008 document CMYK converter over the ICC-005 CMYK routes: relative
// colorimetric with black-point compensation between the CMYK profile and Vecto's
// working space (extended linear sRGB). Implements core::CmykConverter; the
// application installs make_cmyk_converter_factory() with the core registry.
#include "vecto/color/icc.hpp"
#include "vecto/core/cmyk_conversion.hpp"

#include <memory>

namespace vecto::color {

// Throws std::runtime_error unless the profile qualifies as both a CMYK source and
// a CMYK destination (A2B and B2A LUTs).
[[nodiscard]] std::shared_ptr<const core::CmykConverter> make_cmyk_converter(
    std::shared_ptr<const icc::Profile> profile);
// Resolved document profile bytes to a converter; null when the bytes do not load
// or do not qualify (the document then renders CMYK with the uncalibrated fallback).
[[nodiscard]] core::CmykConverterFactory make_cmyk_converter_factory();

}  // namespace vecto::color
