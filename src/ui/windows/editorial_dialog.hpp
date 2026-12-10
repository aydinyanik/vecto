#pragma once
#include "vecto/core/editor_types.hpp"
#include "vecto/core/editorial.hpp"
#include <QtCore/QString>
#include <stop_token>
#include <string>
#include <vector>
class QWidget;
namespace vecto::ui::windows {
struct PreparedOtioImport final {
  core::PreparedEditorialImport document;
  std::vector<std::string> report;
};
// File › Import OpenTimelineIO's worker (also API-024's import job): reads the file (at most 32 MiB), parses it,
// prepares its media (unresolved media become placeholders listed in the report) and the new artboard. Throws.
[[nodiscard]] PreparedOtioImport prepare_otio_import(const QString& file, double rate, const core::Document& base,
                                                     const core::Uuid& active, std::stop_token);
// File › Export Editable OpenTimelineIO's atomic write; false when stopped before publication. Throws.
bool write_otio_file(const QString& file, const std::string& text, std::stop_token);
bool import_editorial_dialog(core::EditorServices&, QWidget*, QString file = {});
bool export_editorial_dialog(core::EditorServices&, QWidget*, QString file = {});
}
