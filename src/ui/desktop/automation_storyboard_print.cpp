#include "automation_storyboard_print.hpp"
#include "automation_protocol.hpp"
#include "../windows/storyboard_print.hpp"
#include "vecto/core/automation_output.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QFileInfo>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>

namespace vecto_desktop::automation {
namespace {
bool flag(const QJsonObject& o, const QString& key, bool fallback) {
  if (!o.contains(key) || o.value(key).isNull()) return fallback;
  if (!o.value(key).isBool()) throw Error("invalid_request", "Expected a boolean");
  return o.value(key).toBool();
}
}  // namespace

QJsonObject storyboard_pdf(vecto::core::EditorServices& editor, const QJsonObject& params) {
  using namespace vecto::ui::windows;
  const auto& document = editor.session.document();
  const auto target = string(params, "board").toStdString();
  const auto& boards = document.artboards();
  const auto board = std::ranges::find_if(boards, [&](const auto& b) { return b.id.text() == target; });
  if (board == boards.end()) throw Error("not_found", "The board does not exist");

  const auto path_value = params.value("path");
  if (!path_value.isString() || path_value.toString().isEmpty() || path_value.toString().toUtf8().size() > 4096)
    throw Error("invalid_request", "Paths are nonempty strings of at most 4096 bytes");
  const auto path = path_value.toString();
  if (QFileInfo(path).suffix().compare(QStringLiteral("pdf"), Qt::CaseInsensitive) != 0)
    throw Error("invalid_path", "The path must end in .pdf");
  // The same destination rules as every other bridge export (absolute, normalized, overwrite).
  const auto destination = std::filesystem::path(path.toStdU16String());
  if (const auto refused = vecto::core::validate_output_destination(destination, flag(params, "overwrite", false)))
    throw Error(QString::fromStdString(refused->code), refused->message.c_str());

  StoryboardPrintOptions options;
  if (params.contains("page") && !params.value("page").isNull()) {
    const auto paper = storyboard_paper(string(params, "page", 16));
    if (!paper) throw Error("invalid_request", "page is a4, a3, letter or tabloid");
    options.paper = *paper;
  }
  if (params.contains("orientation") && !params.value("orientation").isNull()) {
    const auto orientation = string(params, "orientation", 16);
    if (orientation != "portrait" && orientation != "landscape")
      throw Error("invalid_request", "orientation is portrait or landscape");
    options.landscape = orientation == "landscape";
  }
  if (params.contains("per_row") && !params.value("per_row").isNull()) {
    const auto per_row = number(params, "per_row");
    if (per_row < 1 || per_row > 6 || per_row != std::floor(per_row))
      throw Error("out_of_range", "per_row is a whole number from 1 to 6");
    options.per_row = static_cast<int>(per_row);
  }
  const auto show = params.contains("show") && !params.value("show").isNull() ? object(params, "show") : QJsonObject{};
  options.timing = flag(show, "timing", true);
  options.camera = flag(show, "camera", true);
  options.notes = flag(show, "notes", true);

  const auto written = write_storyboard_pdf(editor, board->id, path, options);
  if (!written.error.isEmpty()) {
    const auto message = written.error.toStdString();
    throw Error(message.find("no shots") != std::string::npos ? "not_applicable" : "operation_failed",
                message.c_str());
  }
  return {{"status", "written"}, {"board", text(board->id.text())}, {"path", path},
          {"pages", written.pages}, {"shots", written.shots}, {"bytes", static_cast<qint64>(QFileInfo(path).size())}};
}
}  // namespace vecto_desktop::automation
