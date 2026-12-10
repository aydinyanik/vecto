#pragma once
#include "vecto/application/output_batch.hpp"
#include "vecto/application/pdf_export.hpp"
#include <filesystem>
#include <functional>
#include <span>
#include <stop_token>
#include <vector>

namespace vecto::renderer { class OutputRenderer; }

namespace vecto::application {
struct PrintPlacement;

struct PdfJobResult final {
  std::filesystem::path path;
  std::size_t pages{};
  std::uintmax_t bytes{};
  PdfPageStats stats;
  std::vector<PdfFinding> findings;
};

// Worker-only PDF delivery (docs/features/pdf-export.md section 5): evaluates
// each file's captured artboard in order, compiles one page per file and
// publishes a single document atomically at `destination`. Blocker findings,
// cancellation and backend errors leave the destination untouched.
PdfJobResult export_pdf(renderer::OutputRenderer&, std::span<OutputBatchFile* const> files,
                        const std::filesystem::path& destination, std::stop_token,
                        const std::function<void(std::size_t page)>& progress,
                        std::span<const PrintPlacement> sheets = {}, unsigned copies = 1,
                        bool collate = true, bool reverse_order = false, bool duplex = false);

// Final-quality raster fallbacks of PDF pages, rendered by `output` on its thread.
[[nodiscard]] PdfRasterizer pdf_output_rasterizer(renderer::OutputRenderer& output);
[[nodiscard]] PdfFillRasterizer pdf_output_fill_rasterizer(renderer::OutputRenderer& output);

// Files of `job` that a combined PDF starting at `first` includes as pages.
std::vector<OutputBatchFile*> combined_pdf_pages(OutputBatch& job,
                                                              OutputBatchFile& first);

}  // namespace vecto::application
