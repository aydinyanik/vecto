#pragma once
#include "image_link_job.hpp"
#include "vecto/application/psd_import.hpp"
#include "vecto/application/svg_import.hpp"
#include <QtCore/QString>
#include <optional>

namespace vecto::ui::windows {
// The worker half of File › Place for SVG and layered Photoshop documents (svg_import_dialog.cpp): reads
// and decodes `file`, then prepares the artwork's embedded/layer images. Throws on failure; no Qt widgets.
struct PreparedSvgImport final {
  application::SvgArtwork artwork;
  ImageLinkJob::Cache images;
  std::optional<application::PsdImport> psd;
};
[[nodiscard]] bool photoshop_file(const QString& file);
[[nodiscard]] PreparedSvgImport prepare_svg_import(const QString& file, const QString& resource_directory,
                                                   const QString& name);
// The user-facing notes about content a Photoshop placement could not represent (empty when none).
[[nodiscard]] QString photoshop_notes(const application::PsdImport&);
}  // namespace vecto::ui::windows
