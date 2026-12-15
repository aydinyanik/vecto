#pragma once
// Codec of document.data (docs/features/data-sources.md 3.1, 12): optional when read; absent
// means no sources. Embedded bytes are stored as base64 in the scene with their SHA-256; a
// source over the 16 MiB embed bound stores its location and digest only.
#include "serialization_json_value.hpp"
#include "vecto/core/data_source.hpp"

#include <ostream>
#include <span>
#include <string>
#include <vector>

namespace vecto::core {

// Writes `,\n  "data": [...]` when there are sources.
void write_data_sources(std::ostream&, std::span<const DataSourceIntent>);
// Reads the root's optional "data" member into `sources`; false with `error` on invalid data.
[[nodiscard]] bool read_data_sources(const Json& root, std::vector<DataSourceIntent>& sources, std::string& error);

}  // namespace vecto::core
