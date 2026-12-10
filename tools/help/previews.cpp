#include "previews.hpp"
#include "vecto/core/evaluator.hpp"
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonObject>
#include <QtCore/QStringList>
#include <algorithm>
#include <stdexcept>

namespace {
using namespace vecto::core;
QString number(double value) { return QString::number(value, 'g', 9); }
QString point(Point value) { return number(value.x) + ' ' + number(value.y) + ' '; }
void svg(const CanonicalPath& path, const QString& title, const QString& filename, bool fill) {
  QString data;
  for (const auto& element : path.elements) {
    switch (element.verb) {
      case PathVerb::move: data += 'M' + point(element.points[0]); break;
      case PathVerb::line: data += 'L' + point(element.points[0]); break;
      case PathVerb::quadratic: data += 'Q' + point(element.points[0]) + point(element.points[1]); break;
      case PathVerb::cubic: data += 'C' + point(element.points[0]) + point(element.points[1]) + point(element.points[2]); break;
      case PathVerb::close: data += 'Z'; break;
    }
  }
  if (data.isEmpty()) throw std::runtime_error("Empty primitive help preview: " + title.toStdString());
  const auto bounds = path.bounds;
  const auto extent = std::max({bounds.width, bounds.height, 1.0});
  const auto padding = extent * .12;
  const auto width = std::max(bounds.width, extent * .25) + 2 * padding;
  const auto height = std::max(bounds.height, extent * .25) + 2 * padding;
  const auto x = bounds.x + bounds.width * .5 - width * .5;
  const auto y = bounds.y + bounds.height * .5 - height * .5;
  const auto box = number(x) + ' ' + number(y) + ' ' + number(width) + ' ' + number(height);
  const auto source = QStringLiteral(
      "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"%1\" role=\"img\" aria-labelledby=\"title\">"
      "<title id=\"title\">%2</title><path d=\"%3\" fill=\"%4\" fill-rule=\"%5\" "
      "stroke=\"#ffae73\" stroke-width=\"%6\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/></svg>\n")
      .arg(box, title.toHtmlEscaped(), data, fill ? "#d77740" : "none",
           path.fill_rule == FillRule::even_odd ? "evenodd" : "nonzero", number(extent / 180));
  QFile file(filename);
  if (!file.open(QIODevice::WriteOnly) || file.write(source.toUtf8()) < 0)
    throw std::runtime_error("Cannot write primitive help preview");
}
QStringList choices(std::string_view id) {
  for (const auto& property : pattern_grid_properties())
    if (property.id == id) return QString::fromStdString(std::string(property.choices)).split('|');
  return {};
}
} // namespace

QJsonArray primitive_help_previews(const QString& directory) {
  QDir dir(directory);
  if (!dir.mkpath(".")) throw std::runtime_error("Cannot create help preview directory");
  QJsonArray result;
  const auto write = [&](const QString& id, const QString& label, QJsonArray examples) {
    result.append(QJsonObject{{"id", id}, {"label", label}, {"examples", examples}});
  };
  QJsonArray rectangles;
  for (const auto& [name, radius] : {std::pair{"Rectangle", 0.0}, {"Rounded corners", 32.0}}) {
    const auto file = QString("rectangle-%1.svg").arg(rectangles.size());
    svg(make_rounded_rectangle_path(240, 160, radius), name, dir.filePath(file), true);
    rectangles.append(QJsonObject{{"file", file}, {"label", name}});
  }
  write("rectangle", "Rectangle", rectangles);
  for (const auto& type : kPrimitiveTypes) {
    if (type.kind == PrimitiveKind::parametric_3d) continue;
    PrimitiveIntent p;
    p.kind = type.kind;
    const auto id = QString::fromUtf8(type.id.data(), qsizetype(type.id.size()));
    const auto label = QString::fromUtf8(type.label.data(), qsizetype(type.label.size()));
    QJsonArray examples;
    const auto add = [&](QString caption, bool fill = false) {
      const auto file = id + '-' + QString::number(examples.size()) + ".svg";
      svg(make_primitive_path(p), label + ": " + caption, dir.filePath(file), fill);
      examples.append(QJsonObject{{"file", file}, {"label", caption}});
    };
    if (type.kind == PrimitiveKind::pattern_grid) {
      const auto modes = choices("primitive.pattern.mode");
      for (qsizetype i = 0; i < modes.size(); ++i) {
        p.pattern_grid.mode = static_cast<PatternGridMode>(i);
        add(modes[i]);
      }
      p.pattern_grid.mode = PatternGridMode::brick;
      const auto bonds = choices("primitive.pattern.bond");
      for (qsizetype i = 0; i < bonds.size(); ++i) {
        p.pattern_grid.bond = static_cast<BrickBond>(i);
        add("Brick — " + bonds[i]);
      }
      p.pattern_grid.mode = PatternGridMode::polar;
      const auto radial = choices("primitive.pattern.radial_lines");
      for (qsizetype i = 0; i < radial.size(); ++i) {
        p.pattern_grid.radial_lines = static_cast<RadialGridLines>(i);
        add("Polar — " + radial[i]);
      }
      p.pattern_grid.mode = PatternGridMode::hat;
      const auto hats = choices("primitive.pattern.hat_lines");
      for (qsizetype i = 0; i < hats.size(); ++i) {
        p.pattern_grid.hat_lines = static_cast<HatGridLines>(i);
        add("Polykite — " + hats[i]);
      }
      p.pattern_grid = {};
      p.pattern_grid.mode = PatternGridMode::hexagonal;
      p.pattern_grid.output = PatternGridOutput::cells;
      p.pattern_grid.gap_x = p.pattern_grid.gap_y = .12;
      add("Closed cells with gaps", true);
      p.pattern_grid.clip = PatternGridClip::whole_cells;
      add("Whole cells at the boundary", true);
    } else if (type.kind == PrimitiveKind::fractal_curve) {
      for (std::size_t i = 0; i < kFractalCurveDefinitions.size(); ++i) {
        p.fractal_algorithm = static_cast<FractalCurveAlgorithm>(i);
        add(QString::fromUtf8(kFractalCurveDefinitions[i].name.data(),
                             qsizetype(kFractalCurveDefinitions[i].name.size())));
      }
    } else if (type.kind == PrimitiveKind::tetromino) {
      for (int i = 0; i < 7; ++i) {
        p.tetromino_shape = static_cast<TetrominoShape>(i);
        add(QStringList{"I", "O", "T", "S", "Z", "J", "L"}[i], true);
      }
    } else if (type.kind == PrimitiveKind::qr_code) {
      p.qr_code.text = "Vecto"; p.qr_code.email = "hello@example.com";
      p.qr_code.phone = "+12025550123"; p.qr_code.ssid = "Example network";
      p.qr_code.password = "example-password"; p.qr_code.name = "Example contact";
      p.qr_code.summary = "Example event"; p.qr_code.start = "20260930T100000Z";
      p.qr_code.end = "20260930T110000Z"; p.qr_code.latitude = 48.86; p.qr_code.longitude = 2.35;
      const QStringList names{"Website", "Text", "Email", "Phone", "SMS", "WhatsApp", "Wi-Fi", "Contact", "Location", "Event"};
      for (int i = 0; i < names.size(); ++i) {
        p.qr_code.type = static_cast<QrPayloadKind>(i);
        add(names[i] + " example", true);
      }
    } else if (type.kind == PrimitiveKind::grid) {
      add("Horizontal and vertical lines");
      p.grid_horizontal_lines = false; add("Vertical lines");
      p.grid_horizontal_lines = true; p.grid_vertical_lines = false; add("Horizontal lines");
    } else if (type.kind == PrimitiveKind::background) {
      p.width = 320; p.height = 180; add("Fills its artboard", true);
    } else if (type.kind == PrimitiveKind::material) {
      p.width = 320; p.height = 180; add("Covers its artboard", true);
    } else if (type.kind == PrimitiveKind::arrow) {
      p.height = 100; add("Single-ended", true);
      p.double_sided = true; add("Double-ended", true);
    } else {
      const bool open = type.kind == PrimitiveKind::arc || type.kind == PrimitiveKind::line ||
          type.kind == PrimitiveKind::spiral || type.kind == PrimitiveKind::rose ||
          type.kind == PrimitiveKind::maurer_rose || type.kind == PrimitiveKind::lissajous ||
          type.kind == PrimitiveKind::hypocycloid;
      if (type.kind == PrimitiveKind::capsule || type.kind == PrimitiveKind::trapezoid ||
          type.kind == PrimitiveKind::parallelogram || type.kind == PrimitiveKind::speech_bubble) p.height = 140;
      add(label, !open);
    }
    write(id, label, examples);
  }
  return result;
}
