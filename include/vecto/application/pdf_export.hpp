#pragma once
#include "vecto/application/pdf_plan.hpp"
#include "vecto/core/cmyk_conversion.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/icc_profile_resource.hpp"
#include "vecto/core/pdf_output_settings.hpp"
#include <array>
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

namespace vecto::application {
struct OutputSnapshot;

// Final-quality raster of an isolated scene region: premultiplied linear-sRGB.
struct PdfRaster final {
  std::uint32_t width{}, height{};
  std::vector<std::array<float, 4>> rgba;
};
using PdfRasterizer = std::function<PdfRaster(const core::EvaluatedScene&, core::Rect region,
                                              double scale, std::stop_token)>;
using PdfFillRasterizer = std::function<PdfRaster(const core::DrawItem&,
    const core::EvaluatedAppearanceEntry&, core::Rect local_region, double local_scale,
    std::stop_token)>;

// One preflight finding. Blockers stop publication; notices are reported.
struct PdfFinding final {
  enum class Severity : std::uint8_t { notice, warning, blocker };
  Severity severity{Severity::notice};
  std::string message;
  std::string page;  // Artboard name; empty for document-wide findings.
};

// Resolved print color context of one export (all pages share it).
struct PdfColorSetup final {
  core::PdfSettings settings;
  core::ColorProfile rgb_profile{core::ColorProfile::srgb};
  core::IccProfileRef cmyk_source;   // Document CMYK characterization (may be empty).
  core::IccProfileRef cmyk_output;   // Output condition (CMYK modes).
  std::shared_ptr<const core::CmykConverter> output_converter;  // Into the output condition.
  bool preserve_cmyk_numbers{};      // Source and output conditions match.
  // Named inks (Spot swatches): identity -> exported colorant name.
  std::vector<std::pair<core::Uuid, std::string>> inks;
};

struct PdfPageSettings final {
  std::string name;                  // Artboard name for findings.
  double points_per_unit{.75};       // 72/96 x physical output scale.
  core::Rect trim_world;             // Artboard (without bleed) in world units.
  bool board_background{true};       // Standard PDF: paint the artboard color.
  bool require_composite_overprint{}; // Everyday print must not silently knock out overprinting paint.
};

struct PdfPageStats final {
  std::size_t vector_paths{}, gradients{}, images{}, raster_scopes{}, raster_fills{},
      outlined_text_runs{}, ink_paints{}, overprint_paints{}, process_conversions{};
};

// Compiles one evaluated artboard page. Throws on cancellation. Findings are
// appended; blocker findings mean the page must not be published.
pdf::PagePlan compile_pdf_page(const core::EvaluatedScene&, const PdfPageSettings&,
                               const PdfColorSetup&, const PdfRasterizer&,
                               const PdfFillRasterizer&, std::vector<PdfFinding>& findings,
                               PdfPageStats& stats, std::stop_token = {});

// Validates the export-wide color setup (profiles, X-4 output condition) and
// fills the document-level plan fields. Throws with an actionable message.
pdf::DocumentPlan pdf_document_plan(const PdfColorSetup&, std::string title,
                                    std::vector<PdfFinding>& findings);

// Export-wide color policy of a captured output (throws when a required output
// condition cannot be resolved).
[[nodiscard]] PdfColorSetup pdf_color_setup(const OutputSnapshot&);
// Page geometry of one evaluated artboard of the snapshot.
[[nodiscard]] PdfPageSettings pdf_page_settings(const OutputSnapshot&, const core::EvaluatedScene&);

// Ink identity: canonical PDF colorant name of a document ink definition.
[[nodiscard]] bool reserved_pdf_colorant_name(std::string_view) noexcept;

}  // namespace vecto::application
