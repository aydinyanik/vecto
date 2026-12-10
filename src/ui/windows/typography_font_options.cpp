#include "typography_font_options.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/text_commands.hpp"

namespace vecto::ui::windows {

QString typography_weight_description(const TypographyFontOptions& options) {
  QStringList weights;
  for (const auto& weight : options.weights)
    weights.append(QStringLiteral("%1 (%2)").arg(weight.name, QString::number(weight.value)));
  if (options.variable)
    return QStringLiteral("Variable weights · %1–%2\nSmooth weight animation with Linear or Spline keys.\nFont-defined weights: %3")
        .arg(QString::number(options.minimum), QString::number(options.maximum), weights.join(QStringLiteral(", ")));
  if (weights.isEmpty()) return QStringLiteral("Weight information unavailable for this font.");
  return QStringLiteral("Discrete weights · static font\nAvailable weights: %1\nWeight animation switches between these faces. Choose a variable-weight font for smooth transitions.")
      .arg(weights.join(QStringLiteral(", ")));
}

QRawFont typography_requested_font(const QString& family, const QString& style) {
  QFont font = QFontDatabase::font(family, style, 12);
  font.setItalic(style.contains("Italic", Qt::CaseInsensitive) || style.contains("Oblique", Qt::CaseInsensitive));
  return QRawFont::fromFont(font);
}

std::optional<quint16> typography_variable_weight_axis(const QByteArray& axes) {
  if (axes.size() < 16) return std::nullopt;
  const auto offset = qFromBigEndian<quint16>(axes.constData() + 4);
  const auto count = qFromBigEndian<quint16>(axes.constData() + 8);
  const auto size = qFromBigEndian<quint16>(axes.constData() + 10);
  if (size < 20) return std::nullopt;
  for (quint16 i = 0; i < count; ++i) {
    const qsizetype at = offset + qsizetype(i) * size;
    if (at + 20 > axes.size()) break;
    if (axes.mid(at, 4) == "wght") return i;
  }
  return std::nullopt;
}

TypographyFontOptions typography_font_options(const core::EditorServices& editor,
    const QString& family, const QString& style) {
  TypographyFontOptions result;
  const auto italic = [](const QString& s) { return s.contains("Italic", Qt::CaseInsensitive) || s.contains("Oblique", Qt::CaseInsensitive); };
  const auto raw = typography_requested_font(family, style);
  const auto word = [](const QByteArray& data, qsizetype offset) -> quint16 {
    return offset >= 0 && offset + 2 <= data.size() ? qFromBigEndian<quint16>(data.constData() + offset) : 0;
  };
  const auto fixed = [](const QByteArray& data, qsizetype offset) -> double {
    return offset >= 0 && offset + 4 <= data.size() ? qFromBigEndian<qint32>(data.constData() + offset) / 65536.0 : 0;
  };
  const auto append_weight = [&](double value, const QString& name) {
    if (std::ranges::none_of(result.weights, [&](const auto& w) { return w.value == value; }))
      result.weights.push_back({value, name});
  };
  // The editor's catalog can be partial (for example after a font-manager
  // preview). Resolve all installed faces, not just the previously seen face.
  const auto styles = QFontDatabase::styles(family);
  const bool matching_style = std::ranges::any_of(styles, [&](const auto& s) { return italic(s) == italic(style); });
  for (const auto& face_style : styles) {
    if (matching_style && italic(face_style) != italic(style)) continue;
    const auto face = QRawFont::fromFont(QFontDatabase::font(family, face_style, 12));
    const auto native_weight = word(face.fontTable("OS/2"), 4);
    // Fontconfig's weight conversion can approximate values such as Semilight
    // 350 as 316. Display and author the value stored in the font itself.
    append_weight(native_weight >= 1 && native_weight <= 1000 ? native_weight
        : std::clamp(QFontDatabase::weight(family, face_style), 1, 1000), face_style);
  }
  if (result.weights.empty()) for (const auto& face : editor.text.fonts())
    if (QString::fromStdString(face.family).compare(family, Qt::CaseInsensitive) == 0 && italic(QString::fromStdString(face.style)) == italic(style))
      append_weight(face.weight, QString::fromStdString(face.style));
  const auto names = raw.fontTable("name");
  const auto name = [&](quint16 id) {
    QString fallback;
    const auto count = word(names, 2), strings = word(names, 4);
    for (quint16 i = 0; i < count; ++i) {
      const qsizetype offset = 6 + i * 12;
      if (word(names, offset + 6) != id) continue;
      const qsizetype length = word(names, offset + 8), start = strings + word(names, offset + 10);
      if (start + length > names.size()) continue;
      const auto platform = word(names, offset);
      QString text;
      if (platform == 0 || platform == 3) {
        for (qsizetype p = start; p + 1 < start + length; p += 2) text += QChar(word(names, p));
      } else text = QString::fromLatin1(names.constData() + start, length);
      if (word(names, offset + 4) == 0x409) return text;
      if (fallback.isEmpty()) fallback = text;
    }
    return fallback;
  };
  const auto axes = raw.fontTable("fvar");
  const auto axes_offset = word(axes, 4), count = word(axes, 8), axis_size = word(axes, 10);
  if (const auto weight_axis = typography_variable_weight_axis(axes)) {
    const auto i = *weight_axis;
    const qsizetype offset = axes_offset + i * axis_size;
    result.variable = true; result.minimum = fixed(axes, offset + 4); result.maximum = fixed(axes, offset + 12);
    const auto instance_count = word(axes, 12), instance_size = word(axes, 14);
    for (quint16 instance = 0; instance < instance_count; ++instance) {
      const qsizetype at = axes_offset + count * axis_size + instance * instance_size;
      if (at + instance_size > axes.size() || instance_size < 4 + count * 4) break;
      const auto value = fixed(axes, at + 4 + i * 4);
      const auto label = name(word(axes, at));
      if (label.isEmpty()) continue;
      const auto found = std::ranges::find(result.weights, value, &TypographyFontOptions::Weight::value);
      if (found == result.weights.end()) result.weights.push_back({value, label}); else found->name = label;
    }
  }
  std::ranges::sort(result.weights, {}, &TypographyFontOptions::Weight::value);
  if (!result.variable && !result.weights.empty()) {
    result.minimum = result.weights.front().value; result.maximum = result.weights.back().value;
  }
  for (const char* table : {"GSUB", "GPOS"}) {
    const auto data = raw.fontTable(table);
    if (data.size() < 10) continue;
    const auto offset = word(data, 6), features = word(data, offset);
    for (quint16 i = 0; i < features; ++i) {
      const auto at = offset + 2 + i * 6;
      if (at + 6 <= data.size()) result.features.insert(data.mid(at, 4).toStdString());
    }
  }
  return result;
}

}  // namespace vecto::ui::windows
