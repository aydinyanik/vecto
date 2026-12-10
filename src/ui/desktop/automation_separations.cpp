#include "automation_separations.hpp"
#include "automation_protocol.hpp"
#include "../../application/pdf_separation_job.hpp"
#include "vecto/application/output.hpp"
#include "vecto/core/artboard_render_settings.hpp"
#include "vecto/core/automation_output.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QDir>
#include <QtCore/QJsonArray>
#include <QtGui/QImage>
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

bool present(const QJsonObject& o, const QString& key) {
  return o.contains(key) && !o.value(key).isNull();
}

QString severity_name(vecto::application::PdfFinding::Severity severity) {
  switch (severity) {
    case vecto::application::PdfFinding::Severity::blocker: return QStringLiteral("blocker");
    case vecto::application::PdfFinding::Severity::warning: return QStringLiteral("warning");
    case vecto::application::PdfFinding::Severity::notice: break;
  }
  return QStringLiteral("notice");
}

// A file-name-safe form of a plate name.
QString file_stem(std::size_t index, const std::string& name) {
  QString stem = QString::fromStdString(name);
  for (auto& c : stem)
    if (!c.isLetterOrNumber() && c != QLatin1Char('-') && c != QLatin1Char('_')) c = QLatin1Char('_');
  return QStringLiteral("%1-%2").arg(index + 1, 2, 10, QLatin1Char('0')).arg(stem);
}

}  // namespace

QJsonObject output_separations(vecto::core::EditorServices& editor, const QJsonObject& params) {
  using namespace vecto;
  const auto& document = editor.session.document();
  const auto target = string(params, "artboard").toStdString();
  const auto& boards = document.artboards();
  const auto board = std::ranges::find_if(boards, [&](const auto& b) { return b.id.text() == target; });
  if (board == boards.end()) throw Error("not_found", "The artboard does not exist");
  const auto* setting = core::active_render_setting(*board);
  if (!setting) throw Error("not_applicable", "The artboard has no render setting");

  double scale = 1;
  if (present(params, "scale")) {
    scale = number(params, "scale");
    if (!std::isfinite(scale) || scale < 0.05 || scale > 8) throw Error("out_of_range", "scale is 0.05 to 8");
  }
  std::optional<core::Point> point;
  if (present(params, "point")) {
    const auto at = object(params, "point");
    point = core::Point{number(at, "x"), number(at, "y")};
  }
  std::optional<QString> directory;
  if (present(params, "directory")) {
    directory = string(params, "directory", 4096);
    if (!QDir::isAbsolutePath(*directory) || !QDir(*directory).exists())
      throw Error("invalid_path", "directory is an existing absolute folder");
  }
  const bool overwrite = flag(params, "overwrite", false);

  application::SeparationPreview preview;
  try {
    auto values = core::render_setting_values(*board, *setting);
    values.output_preset.upscale = 1;
    preview = application::render_separation_preview(
        application::capture_output(editor, board->id, setting->id, values), scale);
  } catch (const Error&) {
    throw;
  } catch (const std::exception& failure) {
    throw Error("operation_failed", failure.what());
  }

  const auto& plates = preview.plates;
  const std::size_t area = static_cast<std::size_t>(plates.width) * plates.height;
  const auto inks = point ? preview.inks_at(*point) : std::vector<float>{};
  QJsonArray plate_rows;
  double total = 0;
  for (std::size_t i = 0; i < plates.plates.size(); ++i) {
    const auto& plate = plates.plates[i];
    double sum = 0;
    int maximum = 0;
    for (const auto tint : plate.tint) {
      sum += tint;
      maximum = std::max<int>(maximum, tint);
    }
    QJsonObject row{{"name", text(plate.name)}, {"process", plate.process},
                    {"appearance_cmyk", QJsonArray{double(plate.appearance_cmyk[0]), double(plate.appearance_cmyk[1]),
                                                   double(plate.appearance_cmyk[2]), double(plate.appearance_cmyk[3])}},
                    {"mean_ink", area ? sum / static_cast<double>(area) / 255.0 : 0.0},
                    {"max_ink", maximum / 255.0}};
    if (point) {
      const double ink = i < inks.size() ? static_cast<double>(inks[i]) : 0.0;
      row.insert("ink_at_point", ink);
      total += ink;
    }
    if (directory) {
      const auto path = QDir(*directory).filePath(file_stem(i, plate.name) + QStringLiteral(".png"));
      if (const auto refused = core::validate_output_destination(std::filesystem::path(path.toStdU16String()), overwrite))
        throw Error(QString::fromStdString(refused->code), refused->message.c_str());
      // Grayscale like a printing film: full ink is black, no ink is white.
      QImage image(static_cast<int>(plates.width), static_cast<int>(plates.height), QImage::Format_Grayscale8);
      for (std::uint32_t y = 0; y < plates.height; ++y) {
        auto* line = image.scanLine(static_cast<int>(y));
        for (std::uint32_t x = 0; x < plates.width; ++x)
          line[x] = static_cast<uchar>(255 - plate.tint[static_cast<std::size_t>(y) * plates.width + x]);
      }
      if (!image.save(path, "PNG")) throw Error("operation_failed", "A plate image could not be written");
      row.insert("path", path);
    }
    plate_rows.append(row);
  }
  QJsonArray findings;
  for (const auto& finding : preview.findings)
    findings.append(QJsonObject{{"severity", severity_name(finding.severity)}, {"message", text(finding.message)}});
  QJsonArray approximations;
  for (const auto& note : plates.approximations) approximations.append(text(note));
  QJsonObject result{{"artboard", text(board->id.text())}, {"render_setting", text(setting->id.text())},
                     {"color", text(core::pdf_color_mode_name(preview.mode))},
                     {"rgb_setting_previewed_as_cmyk", preview.rgb_setting},
                     {"output_condition", text(preview.output_condition)},
                     {"width", static_cast<qint64>(plates.width)}, {"height", static_cast<qint64>(plates.height)},
                     {"plates", plate_rows}, {"findings", findings}, {"approximations", approximations}};
  if (point) {
    result.insert("point", QJsonObject{{"x", point->x}, {"y", point->y}});
    result.insert("on_page", !inks.empty());
    result.insert("total_ink", total);
  }
  return result;
}

}  // namespace vecto_desktop::automation
