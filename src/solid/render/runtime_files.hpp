#pragma once
// Locates the path tracer's runtime files beside the executable (build tree) or in
// the installed layout: <bin>/../<libdir>/vecto (libraries, kernels) and
// <bin>/../<datadir>/vecto (environment presets), using the GNUInstallDirs values.
#include <filesystem>
#include <string_view>

namespace vecto::solid {
// The first existing <exe dir>/relative, <exe dir>/../<libdir>/vecto/relative or
// <exe dir>/../<datadir>/vecto/relative; otherwise the exe-dir candidate, so load errors
// name the expected location.
std::filesystem::path solid_runtime_path(std::string_view relative);
// The directory holding environment-presets/: the exe dir or <exe dir>/../<datadir>/vecto
// (the exe dir when neither has it).
std::filesystem::path solid_asset_directory();
}
