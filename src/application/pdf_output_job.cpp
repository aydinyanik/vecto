#include "pdf_output_job.hpp"
#include "vecto/application/output.hpp"
#include "vecto/application/print_plan.hpp"
#include "../renderer/skia_output.hpp"
#include "../renderer/skia_pdf_writer.hpp"
#include "../renderer/skia_appearance_probe.hpp"
#include <cmath>
#include <fstream>
#include <map>
#include <iterator>
#include <stdexcept>

namespace vecto::application {

PdfRasterizer pdf_output_rasterizer(renderer::OutputRenderer& output) {
  return [&output](const core::EvaluatedScene& isolated, core::Rect region, double scale, std::stop_token token) {
    const auto width = std::ceil(region.width * scale), height = std::ceil(region.height * scale);
    if (width < 1 || height < 1 || width * height > 16. * 1024 * 1024)
      throw std::runtime_error("PDF raster tile exceeds the 16 Mi-pixel limit; lower Raster PPI");
    auto crop = output.render(isolated, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height),
                              scale, token, {region.x, region.y});
    return PdfRaster{crop.width, crop.height, std::move(crop.rgba)};
  };
}

PdfFillRasterizer pdf_output_fill_rasterizer(renderer::OutputRenderer& output) {
  return [&output](const core::DrawItem& item, const core::EvaluatedAppearanceEntry& entry, core::Rect region,
                   double scale, std::stop_token token) {
    auto pixels = output.render_fill(item, entry, region, scale, token);
    return PdfRaster{pixels.width, pixels.height, std::move(pixels.rgba)};
  };
}

std::vector<OutputBatchFile*> combined_pdf_pages(OutputBatch& job,
                                                              OutputBatchFile& first) {
  std::vector<OutputBatchFile*> pages;
  bool started = false;
  for (auto& file : job.files) {
    if (&file == &first) started = true;
    if (!started || file.published || file.skipped) continue;
    if (file.snapshot.preset.format != core::OutputFormat::pdf ||
        file.snapshot.preset.pdf != first.snapshot.preset.pdf) continue;
    pages.push_back(&file);
  }
  return pages;
}

PdfJobResult export_pdf(renderer::OutputRenderer& output,
                        std::span<OutputBatchFile* const> files,
                        const std::filesystem::path& destination, std::stop_token stop,
                        const std::function<void(std::size_t)>& progress,
                        std::span<const PrintPlacement> sheets, unsigned copies,
                        bool collate, bool reverse_order, bool duplex) {
  if (copies < 1 || copies > 999) throw std::runtime_error("Invalid PDF copy count");
  if (files.empty()) throw std::runtime_error("PDF job has no pages");
  if (!sheets.empty() && sheets.size() != files.size())
    throw std::runtime_error("Print sheet count differs from captured pages");
  if (duplex && sheets.empty())
    throw std::runtime_error("Two-sided delivery requires resolved print media");
  PdfJobResult result;
  result.path = destination;
  const auto& first = *files.front();
  const auto setup = pdf_color_setup(first.sequence_source ? *first.sequence_source : first.snapshot);
  auto plan = pdf_document_plan(setup, destination.stem().string(), result.findings);
  // Bounded staging estimate: vector pages are small; rasters dominate.
  OutputPublication publication(destination, 64ULL * 1024 * 1024, first.overwrite);
  renderer::PdfWriter writer(publication.file(), plan);
  const auto raster = pdf_output_rasterizer(output);
  const auto fill = pdf_output_fill_rasterizer(output);
  const auto compile = [&](OutputBatchFile* file) {
    auto snapshot = file->sequence_source ? *file->sequence_source : file->snapshot;
    snapshot.frame = file->snapshot.frame;
    core::Document sampled;
    const auto scene = evaluate_output(snapshot, stop, renderer::make_appearance_renderer(), &sampled);
    auto page = pdf_page_settings(snapshot, scene);
    // Print uses physical document units, independent of image/output resolution.
    if (!sheets.empty()) {
      page.points_per_unit = 72.0 / 96.0;
      page.require_composite_overprint = true;
    }
    const auto before = result.findings.size();
    auto compiled = compile_pdf_page(scene, page, setup, raster, fill, result.findings,
                                                  result.stats, stop);
    std::size_t blockers = 0;
    const PdfFinding* first = nullptr;
    for (auto i = before; i < result.findings.size(); ++i)
      if (result.findings[i].severity == PdfFinding::Severity::blocker) {
        if (!first) first = &result.findings[i];
        ++blockers;
      }
    if (first)
      throw std::runtime_error("PDF preflight blocked \"" + page.name + "\": " + first->message +
                               (blockers > 1 ? " (+" + std::to_string(blockers - 1) + " more)" : std::string{}));
    if (!sheets.empty() && result.stats.overprint_paints)
      throw std::runtime_error("Everyday printing cannot simulate overprint; use the production PDF workflow");
    return compiled;
  };
  // Repeated placements share immutable paths/images. Evaluate each captured
  // source once, never once per quantity, sheet slot or copy.
  std::map<const OutputSnapshot*, pdf::PagePlan> compiled_sources;
  std::size_t cache_bytes = 0;
  constexpr std::size_t cache_limit = 64ULL * 1024 * 1024;
  const auto retained_bytes = [](const pdf::PagePlan& page) {
    std::size_t bytes = page.ops.size() * sizeof(pdf::Op);
    for (const auto& op : page.ops) {
      if (const auto* path = std::get_if<pdf::PathOp>(&op); path && path->path)
        bytes += path->path->elements.size() * sizeof(core::PathElement);
      if (const auto* image = std::get_if<pdf::ImageOp>(&op)) {
        if (image->image.samples) bytes += image->image.samples->size();
        if (image->image.alpha) bytes += image->image.alpha->size();
      }
      if (const auto* mask = std::get_if<pdf::MaskedPaintOp>(&op); mask && mask->coverage)
        bytes += mask->coverage->size();
    }
    return bytes;
  };
  std::vector<std::size_t> starts{0};
  for (std::size_t i = 1; i < files.size(); ++i) {
    if (sheets.empty() || sheets[i].sheet_index != sheets[i - 1].sheet_index)
      starts.push_back(i);
  }
  starts.push_back(files.size());
  const auto sheet_count = static_cast<unsigned>(starts.size() - 1);
  const auto sides = duplex ? PrintSides::long_edge : PrintSides::one_sided;
  const auto delivered_count = sheets.empty() ? sheet_count : print_side_count(sheet_count, sides);
  for (unsigned delivered = 0; delivered < delivered_count * copies; ++delivered) {
    if (stop.stop_requested()) throw std::runtime_error("PDF export cancelled");
    progress(result.pages);
    const auto source_side = sheets.empty()
        ? std::optional<unsigned>{print_sheet_index(delivered, sheet_count, copies, collate, reverse_order)}
        : print_side_index(delivered, sheet_count, copies, collate, reverse_order, sides);
    pdf::PagePlan imposed;
    if (!source_side) {
      const auto& media = sheets.front().media;
      imposed.media_width_pt = media.width;
      imposed.media_height_pt = media.height;
      imposed.trim_box_pt = {0, 0, media.width, media.height};
      writer.add_page(imposed, stop);
      ++result.pages;
      continue;
    }
    const auto sheet = *source_side;
    const auto flush = [&] {
      writer.add_page(imposed, stop);
      ++result.pages;
      imposed = {};
    };
    for (std::size_t i = starts[sheet]; i < starts[sheet + 1]; ++i) {
      if (stop.stop_requested()) throw std::runtime_error("PDF export cancelled");
      auto* file = files[i];
      if (sheets.empty()) {
        writer.add_page(compile(file), stop);
        ++result.pages;
        continue;
      }
      if (sheets[i].blank) {
        imposed.media_width_pt = sheets[i].media.width;
        imposed.media_height_pt = sheets[i].media.height;
        imposed.trim_box_pt = {0, 0, imposed.media_width_pt, imposed.media_height_pt};
        continue;
      }
      const auto* source = file->sequence_source ? file->sequence_source.get() : &file->snapshot;
      auto found = compiled_sources.find(source);
      auto placed = found == compiled_sources.end() ? compile(file) : found->second;
      if (found == compiled_sources.end()) {
        const auto bytes = retained_bytes(placed);
        if (bytes <= cache_limit - cache_bytes) {
          compiled_sources.emplace(source, placed);
          cache_bytes += bytes;
        }
      }
      place_print_page(placed, sheets[i]);
      imposed.media_width_pt = placed.media_width_pt;
      imposed.media_height_pt = placed.media_height_pt;
      imposed.trim_box_pt = placed.trim_box_pt;
      if (imposed.ops.size() + placed.ops.size() > 1000000)
        throw std::runtime_error("Imposed sheet exceeds the operation budget; reduce items per sheet");
      imposed.ops.insert(imposed.ops.end(), std::make_move_iterator(placed.ops.begin()),
                         std::make_move_iterator(placed.ops.end()));
    }
    if (!sheets.empty()) flush();
  }
  writer.finish();
  // Validate the finished staging file before atomic publication.
  {
    std::ifstream staged(publication.file(), std::ios::binary);
    char header[8]{};
    staged.read(header, sizeof header);
    if (!staged || std::string_view(header, 5) != "%PDF-")
      throw std::runtime_error("The staged PDF is incomplete; nothing was published");
  }
  result.bytes = std::filesystem::file_size(publication.file());
  if (stop.stop_requested()) throw std::runtime_error("PDF export cancelled");
  publication.commit(stop);
  return result;
}

}  // namespace vecto::application
