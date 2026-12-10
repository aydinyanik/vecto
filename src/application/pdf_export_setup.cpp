#include "pdf_export_internal.hpp"
#include "vecto/application/output.hpp"
#include "vecto/image_io/image_io.hpp"
#include "vecto/core/swatch.hpp"
#include <chrono>
#include <stdexcept>

// Export-wide PDF color policy and page geometry (docs/features/pdf-export.md
// sections 4.4 and 5). Source interpretation, conversion into the output
// condition and the PDF/X-4 declaration are separate decisions.
namespace vecto::application {

PdfColorSetup pdf_color_setup(const OutputSnapshot& snapshot) {
  PdfColorSetup setup;
  setup.settings = snapshot.preset.pdf;
  const auto& document = snapshot.document;
  const auto* board = document.find_artboard(snapshot.artboard);
  const auto output = output_color_profile(snapshot);
  setup.rgb_profile = output.custom() ? core::ColorProfile::srgb : output.built_in;
  setup.cmyk_source = document.color.cmyk_profile();
  for (const auto& swatch : document.swatches.swatches().swatches)
    if (swatch.type == core::SwatchType::spot && swatch.kind == core::SwatchKind::color)
      setup.inks.emplace_back(swatch.id, swatch.name);
  if (!core::pdf_print_policy(setup.settings)) return setup;
  // The output condition: the artboard's CMYK output profile, else the
  // document CMYK profile that already characterizes authored CMYK.
  if (board && board->settings.output_icc && output.cmyk()) setup.cmyk_output = board->settings.output_icc;
  else setup.cmyk_output = setup.cmyk_source;
  if (setup.cmyk_output) {
    setup.output_converter = core::resolve_cmyk_converter(setup.cmyk_output);
    if (!setup.output_converter)
      throw std::runtime_error("The CMYK output profile cannot be resolved; choose another output profile");
  }
  setup.preserve_cmyk_numbers = !setup.cmyk_source || setup.cmyk_source == setup.cmyk_output;
  return setup;
}

PdfPageSettings pdf_page_settings(const OutputSnapshot& snapshot, const core::EvaluatedScene& scene) {
  PdfPageSettings page;
  const auto* board = snapshot.document.find_artboard(snapshot.artboard);
  if (!board || scene.artboards.empty()) throw std::runtime_error("PDF page artboard is missing");
  page.name = board->name;
  const double ppi = board->settings.resolution_ppi;
  // 72/96 x physical scale, where the physical scale is the output size's pixels
  // per document unit relative to the artboard's print resolution.
  page.points_per_unit = 72.0 * snapshot.size.scale / ppi;
  const auto& bleed = board->settings.bleed;
  const auto media = scene.artboard_bounds;
  page.trim_world = {media.x + bleed.left, media.y + bleed.top,
                     media.width - bleed.left - bleed.right, media.height - bleed.top - bleed.bottom};
  page.board_background = !core::pdf_print_policy(snapshot.preset.pdf) && !board->transparent_background;
  return page;
}

pdf::DocumentPlan pdf_document_plan(const PdfColorSetup& setup, std::string title,
                                    std::vector<PdfFinding>& findings) {
  pdf::DocumentPlan plan;
  plan.title = title.empty() ? std::string("Untitled") : std::move(title);
  plan.creator = "Vecto";
  auto id = core::make_uuid_v7().text();
  std::erase(id, '-');
  plan.document_id = id;
  plan.print = core::pdf_print_policy(setup.settings);
  plan.pdf_x4 = setup.settings.standard == core::PdfStandard::pdf_x4;
  plan.cmyk_groups = plan.print;
  plan.rgb_profile = image_io::built_in_icc_profile(setup.rgb_profile);
  if (setup.cmyk_source) plan.cmyk_source_profile = setup.cmyk_source->bytes;
  const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
  const auto days = std::chrono::floor<std::chrono::days>(now);
  const std::chrono::year_month_day date{days};
  const std::chrono::hh_mm_ss time{now - days};
  plan.year = static_cast<int>(date.year());
  plan.month = static_cast<int>(static_cast<unsigned>(date.month()));
  plan.day = static_cast<int>(static_cast<unsigned>(date.day()));
  plan.hour = static_cast<int>(time.hours().count());
  plan.minute = static_cast<int>(time.minutes().count());
  plan.second = static_cast<int>(time.seconds().count());
  if (plan.print) {
    if (!setup.cmyk_output) {
      if (plan.pdf_x4)
        throw std::runtime_error("PDF/X-4 needs a CMYK output condition: assign a document CMYK profile "
                                 "or a CMYK output profile in Artboard Settings");
      findings.push_back({PdfFinding::Severity::warning,
          "No CMYK profile characterizes this export; CMYK is written as uncalibrated device CMYK.", {}});
    } else {
      plan.output_profile = setup.cmyk_output->bytes;
      plan.output_condition_identifier = setup.cmyk_output->description.empty()
          ? std::string("Custom") : setup.cmyk_output->description;
      plan.output_condition = plan.output_condition_identifier;
    }
    if (setup.cmyk_source && !setup.preserve_cmyk_numbers)
      findings.push_back({PdfFinding::Severity::notice,
          "Authored CMYK keeps its document CMYK characterization (ICCBased); the output device "
          "converts it to the output condition.", {}});
  }
  return plan;
}

}  // namespace vecto::application
