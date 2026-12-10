#pragma once
// ICC-008 CMYK converter installation. Core never links an ICC engine: the
// application registers one converter per CMYK profile, and managed entry points
// (evaluation, sampling, rendering, export, UI) install the document's converter
// on their thread. color_in_space uses the innermost installed converter.
#include "vecto/core/color.hpp"
#include "vecto/core/icc_profile_resource.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace vecto::core {

class Document;

// Process-wide, content-addressed LRU. Active scopes/scenes retain their converter
// independently; both successful and failed resolutions count toward this bound.
inline constexpr std::size_t kCmykConverterCacheCapacity = 16;
// Re-registering replaces the cached converter.
void register_cmyk_converter(std::string sha256, std::shared_ptr<const CmykConverter> converter);
[[nodiscard]] std::shared_ptr<const CmykConverter> find_cmyk_converter(std::string_view sha256);
// Builds a converter from resolved profile bytes; null when they do not qualify.
using CmykConverterFactory =
    std::function<std::shared_ptr<const CmykConverter>(const IccProfileResource&)>;
// Installed once by the application. A profile with bytes but no registered
// converter is then built and registered on first use, so every document or
// profile load resolves without separate registration; failures are remembered.
void set_cmyk_converter_factory(CmykConverterFactory factory);
// Null when the profile is absent or unresolved (no bytes), does not qualify, or
// no converter is registered and no factory is installed.
[[nodiscard]] std::shared_ptr<const CmykConverter> resolve_cmyk_converter(const IccProfileRef& profile);
[[nodiscard]] std::shared_ptr<const CmykConverter> document_cmyk_converter(const Document&);
// Alternates of the document's named inks (Spot swatches), sampled at `frame`
// when given (an animated swatch color animates its ink's alternate).
[[nodiscard]] std::shared_ptr<const InkTable> document_ink_table(const Document&,
                                                                 std::optional<double> frame = {});

// Installs a converter (null selects the uncalibrated fallback) and, when given,
// the named-ink table on this thread until destroyed. Scopes nest and restore
// the previous converter and table; a converter-only scope keeps the table.
class CmykConversionScope final {
 public:
  explicit CmykConversionScope(std::shared_ptr<const CmykConverter> converter) noexcept;
  CmykConversionScope(std::shared_ptr<const CmykConverter> converter,
                      std::shared_ptr<const InkTable> inks) noexcept;
  explicit CmykConversionScope(const Document& document);
  ~CmykConversionScope();
  CmykConversionScope(const CmykConversionScope&) = delete;
  CmykConversionScope& operator=(const CmykConversionScope&) = delete;

 private:
  std::shared_ptr<const CmykConverter> converter_;
  const CmykConverter* previous_{};
  std::shared_ptr<const InkTable> inks_;
  const InkTable* previous_inks_{};
};

}  // namespace vecto::core
