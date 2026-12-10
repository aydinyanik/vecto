#pragma once
#include "vecto/application/pdf_export.hpp"
#include "svg_export_internal.hpp"  // Shared capability helpers and scope normalization.
#include <optional>
#include <stop_token>

namespace vecto::application::pdf_detail {
using namespace core;

// Process/ink resolution of one authored or evaluated color.
struct ResolvedColor final {
  pdf::InkSpace space;
  std::vector<float> components;
  double alpha{1};
  bool protected_source{};  // Named ink or number-preserved CMYK.
  bool converted{};         // Authored CMYK/ink became a different encoding.
};
ResolvedColor resolve_color(Color, const PdfColorSetup&);
// True when this color must keep its numbers/ink under the setup's policy.
bool protected_color(Color, const PdfColorSetup&);
bool pdf_blend(BlendMode) noexcept;
// Premultiplied linear-sRGB pixels as 8-bit RGB (setup's RGB profile) + alpha.
pdf::Image rgb_image(std::uint32_t width, std::uint32_t height,
                     std::span<const std::array<float, 4>> premultiplied, const PdfColorSetup&);
std::shared_ptr<const CanonicalPath> rect_path(Rect);

struct ScopePlan final {
  std::size_t begin{}, end{}, scope_begin{}, scope_end{};
  std::optional<std::size_t> scope;
  bool raster{}, backdrop{}, root{};
  std::vector<ScopePlan> children;
};

class PageCompiler final {
 public:
  PageCompiler(const EvaluatedScene& scene, const PdfPageSettings& page, const PdfColorSetup& setup,
               const PdfRasterizer& rasterizer, const PdfFillRasterizer& fill,
               std::vector<PdfFinding>& findings, PdfPageStats& stats, std::stop_token stop);
  pdf::PagePlan run();

 private:
  const EvaluatedScene& scene_;
  const PdfPageSettings& page_;
  const PdfColorSetup& setup_;
  const PdfRasterizer& rasterizer_;
  const PdfFillRasterizer& fill_rasterizer_;
  std::vector<PdfFinding>& findings_;
  PdfPageStats& stats_;
  std::stop_token stop_;
  pdf::PagePlan plan_;
  AffineTransform page_from_world_;
  double raster_scale_{};  // Fallback pixels per world unit.
  std::size_t thin_strokes_{};
  std::size_t open_groups_{};  // Enclosing transparency groups of the op being emitted.
  bool reported_overprint_rgb_{};

  void check() const;
  void finding(PdfFinding::Severity, std::string message);
  ScopePlan plan(std::size_t begin, std::size_t end, std::size_t& cursor,
                 std::optional<std::size_t> scope, bool root);
  void emit(const ScopePlan&);
  void raster(const ScopePlan&);
  bool range_protected(std::size_t begin, std::size_t end, const Rect* within = nullptr) const;
  EvaluatedScene range_scene(std::size_t begin, std::size_t end, std::size_t first_scope,
                             std::size_t scope_end, bool board) const;
  void item(const DrawItem&);
  void painted_path(const DrawItem&, const CanonicalPath&, const EvaluatedAppearanceEntry&,
                    std::shared_ptr<const CanonicalPath> shared);
  void raster_fill(const DrawItem&, std::shared_ptr<const CanonicalPath>,
                   const EvaluatedAppearanceEntry&);
  std::optional<pdf::Paint> paint(const DrawItem&, const EvaluatedAppearanceEntry&, Color color);
  void image_item(const DrawItem&);
  void place_raster(pdf::Image, Rect world_bounds);
};

}  // namespace vecto::application::pdf_detail
