#pragma once
#include "vecto/core/evaluator.hpp"
#include "vecto/text/text_bridge.h"
#include <algorithm>
#include <cstring>
#include <stop_token>

namespace vecto::core::text_resources {
struct Capture final {
  TextFontResources fonts;
  std::size_t bytes{};
  static std::uint8_t receive(void* context, std::uint64_t fingerprint,
      const std::uint8_t* data, std::size_t size) noexcept {
    auto& self = *static_cast<Capture*>(context);
    try {
      if (std::ranges::any_of(self.fonts.blobs, [&](const auto& font) { return font->fingerprint == fingerprint; })) return 1;
      if (!data || !size || size > 64ULL*1024*1024 || self.bytes + size > 128ULL*1024*1024) return 0;
      // Share immutable blobs across layouts without keeping an unbounded strong
      // registry alive after the last layout/snapshot releases its resources.
      thread_local std::vector<std::weak_ptr<const TextFontResource>> pool;
      std::erase_if(pool, [](const auto& entry) { return entry.expired(); });
      for (const auto& weak : pool) if (auto font = weak.lock()) {
        if (font->fingerprint == fingerprint && font->bytes.size() == size &&
            std::memcmp(font->bytes.data(),data,size) == 0) {
          self.fonts.blobs.push_back(std::move(font)); self.bytes += size; return 1;
        }
      }
      auto font = std::make_shared<TextFontResource>();
      font->fingerprint = fingerprint; font->bytes.assign(data,data+size);
      pool.push_back(font); self.fonts.blobs.push_back(std::move(font)); self.bytes += size;
      return 1;
    } catch (...) { return 0; } // Never unwind a C++ exception through Rust.
  }
  static std::uint8_t receive_family(void* context, const VectoTextFontFamilyAlias* alias) noexcept {
    auto& self = *static_cast<Capture*>(context);
    try {
      if (!alias || !alias->requested_utf8 || !alias->resolved_utf8 ||
          alias->requested_length > 128ULL*1024*1024 || alias->resolved_length > 128ULL*1024*1024 ||
          self.bytes + alias->requested_length + alias->resolved_length > 128ULL*1024*1024) return 0;
      TextFontFamilyAlias value{
          {reinterpret_cast<const char*>(alias->requested_utf8), alias->requested_length},
          {reinterpret_cast<const char*>(alias->resolved_utf8), alias->resolved_length}};
      if (std::ranges::find(self.fonts.family_aliases, value) != self.fonts.family_aliases.end()) return 1;
      if (self.fonts.family_aliases.size() >= 4096) return 0;
      self.bytes += value.requested.size() + value.resolved.size();
      self.fonts.family_aliases.push_back(std::move(value));
      return 1;
    } catch (...) { return 0; }
  }
};
// Adds to `fonts` every face `text` can need at any frame: its authored and span fonts at
// each keyed weight and stretch, whether or not it is laid out at the playhead. False when
// the text bridge refused a request (what it did capture stays in `fonts`).
[[nodiscard]] bool complete_text_fonts(const Document&, const TextIntent&, TextFontResources& fonts, std::stop_token = {});
} // namespace vecto::core::text_resources
