#pragma once
#include "vecto/core/editorial.hpp"
#include <filesystem>
#include <stop_token>

namespace vecto::otio {
// Native SDK parsing/serialization lives exclusively in this adapter. Call on
// preparation workers; the result owns no OTIO objects or decoder state.
core::EditorialImport parse_editorial(std::string_view json, const std::filesystem::path& source,
    std::optional<double> fallback_rate = {}, std::stop_token stop = {});
struct EditorialExport final { std::string json; std::vector<std::string> report; };
EditorialExport serialize_editorial(const core::Document&, const core::Uuid& artboard);
} // namespace vecto::otio
