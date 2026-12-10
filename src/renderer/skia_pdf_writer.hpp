#pragma once
#include "vecto/application/pdf_plan.hpp"
#include <filesystem>
#include <memory>
#include <stop_token>

// Skia PDF adapter (docs/features/pdf-export.md section 4.1). Owns every Skia
// PDF descriptor; callers pass only the framework-free plan. Requires the
// pinned Skia with the Vecto PDF print patches (tools/setup_skia_linux.py).
namespace vecto::renderer {

[[nodiscard]] bool pdf_print_backend_available() noexcept;

// Streams one PDF document to `file` page by page. Pages are encoded in order;
// each page's checked print errors throw from add_page or finish.
class PdfWriter final {
 public:
  PdfWriter(const std::filesystem::path& file, const application::pdf::DocumentPlan&);
  ~PdfWriter();
  PdfWriter(const PdfWriter&) = delete;
  PdfWriter& operator=(const PdfWriter&) = delete;
  void add_page(const application::pdf::PagePlan&, std::stop_token = {});
  void finish();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace vecto::renderer
