#pragma once
#include "parameter_handle_symbols.hpp"
#include "include/core/SkPath.h"

namespace vecto::renderer::detail {
// Generated from original Lucide SVG assets and parsed once. No runtime file IO.
const SkPath& parameter_symbol_path(ParameterHandleSymbol symbol);
const SkPath& spatial_view_icon(unsigned index);
}  // namespace vecto::renderer::detail
