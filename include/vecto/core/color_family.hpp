#pragma once
// Color family: the document's editing color profile, soft-proof setup, CMYK profile and blend-mode
// space.

#include <cstdint>

namespace vecto::core {

class Document;
struct DocumentColorIntent;
struct IccProfileRef;
struct ProofSetup;
enum class BlendModeSpace : std::uint8_t;
enum class CompositingPrecision : std::uint8_t;
enum class ColorProfile : std::uint8_t;
enum class RenderingSpace : std::uint8_t;

// Document's color management family, reached as `document.color`. It holds only a
// reference to its Document (see detail::DocumentFamilies).
class ColorFamily final {
public:
  explicit ColorFamily(Document& document) noexcept : document_(document) {}
  ColorFamily(const ColorFamily&) = delete;
  ColorFamily& operator=(const ColorFamily&) = delete;
  [[nodiscard]] DocumentColorIntent color_intent() const noexcept;
  // Editing profile for new colors and color controls. Existing colors keep
  // their own tagged interpretation, so changing it never alters artwork.
  [[nodiscard]] ColorProfile color_profile() const noexcept;
  [[nodiscard]] bool set_color_profile(ColorProfile profile) noexcept;
  // ICC-004 saved soft-proof setup (view configuration; never affects evaluation).
  [[nodiscard]] const ProofSetup& proof_setup() const noexcept;
  [[nodiscard]] bool set_proof_setup(ProofSetup setup);
  // ICC-008 document CMYK profile: the interpretation of every CMYK color. Empty
  // until chosen; a missing resource keeps its digest (unresolved). Evaluation
  // input: changing it re-renders all paint.
  [[nodiscard]] const IccProfileRef& cmyk_profile() const noexcept;
  [[nodiscard]] bool set_cmyk_profile(IccProfileRef profile);
  // Domain of every blend-mode formula. Evaluation input: changing it re-renders all paint.
  [[nodiscard]] BlendModeSpace blend_mode_space() const noexcept;
  [[nodiscard]] bool set_blend_mode_space(BlendModeSpace space) noexcept;
  // Canvas/output compositing target and default object precision. Re-renders all paint.
  [[nodiscard]] CompositingPrecision compositing_precision() const noexcept;
  [[nodiscard]] bool set_compositing_precision(CompositingPrecision value) noexcept;
  // The linear RGB space the 3D path tracer transports light in (ACEScg by default).
  // A conversion setting, not an animated property: authored 3D colors keep their own
  // tags. Converting refuses (returns false, nothing changes) when a 3D material or
  // light color, authored or keyed, lies outside the new space (solid_color.hpp).
  [[nodiscard]] RenderingSpace rendering_space() const noexcept;
  [[nodiscard]] bool convert_rendering_space(RenderingSpace space) noexcept;
  [[nodiscard]] ProofSetup& mutable_proof_setup();

private:
  friend class Document;
  // Family code reaches its Document through doc(): const methods see a const Document, so reads never
  // detach shared copy-on-write stores.
  [[nodiscard]] Document& doc() noexcept { return document_; }
  [[nodiscard]] const Document& doc() const noexcept { return document_; }
  Document& document_;
};

}  // namespace vecto::core
