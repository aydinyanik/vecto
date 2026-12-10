#pragma once
#include "vecto/core/authored_property.hpp"
#include <unordered_set>
namespace vecto::core {
[[nodiscard]] std::span<const AuthoredProperty> audio_fx_properties() noexcept;
[[nodiscard]] bool valid_document_audio_fx(const Document&, std::unordered_set<Uuid>& identities);
}
