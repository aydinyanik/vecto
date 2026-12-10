#include "asset_pack_artwork.hpp"
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QXmlStreamWriter>
#include <array>
#include <stdexcept>

namespace vecto::ui::windows::icon_pack_detail {
namespace {
void require(bool valid) { if (!valid) throw std::runtime_error("Unsupported upstream icon data format (no JavaScript is executed)"); }
void huge(PreparedIconPack& pack, const QString& path, const QByteArray& bytes) {
  if (!path.startsWith("package/dist/esm/") || !path.endsWith("Icon.js")) return;
  const auto source = QString::fromUtf8(bytes);
  static const QRegularExpression declaration("^\\s*(?:/\\*[\\s\\S]*?\\*/\\s*)*const ([A-Za-z0-9]+)Icon = (\\[[\\s\\S]*?\\]);");
  const auto match = declaration.match(source);
  // Upstream also exports aliases by import/re-export, not additional artwork.
  if (!match.hasMatch() && source.startsWith("import ")) return;
  require(match.hasMatch());
  auto json = match.captured(2);
  json.replace(QRegularExpression("([,{]\\s*)([A-Za-z][A-Za-z0-9]*)(\\s*:)"), "\\1\"\\2\"\\3");
  QJsonParseError error;
  const auto document = QJsonDocument::fromJson(json.toUtf8(), &error);
  require(error.error == QJsonParseError::NoError && document.isArray() && !document.array().isEmpty());
  QByteArray svg;
  QXmlStreamWriter writer(&svg);
  writer.writeStartElement("svg"); writer.writeDefaultNamespace("http://www.w3.org/2000/svg");
  writer.writeAttribute("viewBox", "0 0 24 24"); writer.writeAttribute("fill", "none");
  for (const auto& value : document.array()) {
    const auto node = value.toArray(); require(node.size() == 2 && node[0].isString() && node[1].isObject());
    writer.writeStartElement(node[0].toString());
    const auto attributes = node[1].toObject();
    for (auto it = attributes.begin(); it != attributes.end(); ++it) {
      if (it.key() == "key") continue;
      require(it->isString() || it->isDouble());
      auto key = it.key(); key.replace(QRegularExpression("([a-z])([A-Z])"), "\\1-\\2");
      writer.writeAttribute(key.toLower(), it->isString() ? it->toString() : QString::number(it->toDouble()));
    }
    writer.writeEndElement();
  }
  writer.writeEndElement();
  auto name = match.captured(1); name.replace(QRegularExpression("([a-z0-9])([A-Z])"), "\\1-\\2");
  append_icon(pack, path, name.toLower(), "Stroke · Free", svg);
}

// IconPark publishes a concatenation of string literals and these fixed data
// slots. Parse that limited grammar, never evaluate downloaded executable code.
QString render_iconpark(QStringView expression, const std::array<QString, 4>& colors) {
  QString result;
  qsizetype at{};
  bool term = true;
  while (at < expression.size()) {
    while (at < expression.size() && expression[at].isSpace()) ++at;
    if (at == expression.size()) break;
    if (!term) { require(expression[at++] == '+'); term = true; continue; }
    if (expression[at] == '\'') {
      ++at; bool closed{};
      while (at < expression.size()) {
        auto c = expression[at++];
        if (c == '\'') { closed = true; break; }
        if (c == '\\') {
          require(at < expression.size()); c = expression[at++];
          if (c == 'n') c = '\n'; else if (c == 'r') c = '\r'; else if (c == 't') c = '\t';
          else require(c == '\\' || c == '\'' || c == '"');
        }
        result += c;
      }
      require(closed);
    } else {
      const auto start = at;
      while (at < expression.size() && !expression[at].isSpace() && expression[at] != '+') ++at;
      const auto slot = expression.mid(start, at - start);
      if (slot == u"props.size") result += "48";
      else if (slot == u"props.strokeWidth") result += "4";
      else if (slot == u"props.strokeLinecap" || slot == u"props.strokeLinejoin") result += "round";
      else if (slot == u"props.id") result += "vecto-icon";
      else {
        require(slot.size() == 15 && slot.startsWith(u"props.colors[") && slot.back() == ']' && slot[13] >= '0' && slot[13] <= '3');
        result += colors[static_cast<std::size_t>(slot[13].unicode() - '0')];
      }
    }
    term = false;
  }
  require(!term); return result;
}
void iconpark(PreparedIconPack& pack, const QString& path, const QByteArray& bytes) {
  if (!path.startsWith("package/es/icons/") || !path.endsWith(".js")) return;
  const auto source = QString::fromUtf8(bytes);
  static const QRegularExpression wrapper("IconWrapper\\('([a-z0-9-]+)', function \\(props\\) \\{\\s*return ([\\s\\S]+);\\s*\\}\\);");
  static const QRegularExpression runtime_export("^import \\{ ([A-Z_a-z]+) \\} from '../runtime';\\s*export default \\1;\\s*$");
  if (runtime_export.match(source).hasMatch()) return;
  const auto match = wrapper.match(source); require(match.hasMatch());
  static const std::array<QString, 4> variants{"Outline", "Solid", "Two-tone", "Multicolor"};
  const std::array<std::array<QString, 4>, 4> palettes{{
      {"currentColor", "none", "currentColor", "none"}, {"currentColor", "currentColor", "#FFF", "#FFF"},
      {"currentColor", "#2F88FF", "currentColor", "#2F88FF"}, {"currentColor", "#2F88FF", "#FFF", "#43CCF8"}}};
  for (std::size_t i = 0; i < variants.size(); ++i)
    append_icon(pack, path + ':' + variants[i], match.captured(1), variants[i], render_iconpark(match.capturedView(2), palettes[i]).toUtf8());
}
}  // namespace

void append_javascript_file(PreparedIconPack& pack, const QString& path, const QByteArray& bytes) {
  if (pack.pack.release.id == "huge") huge(pack, path, bytes);
  else if (pack.pack.release.id == "iconpark") iconpark(pack, path, bytes);
}
}  // namespace vecto::ui::windows::icon_pack_detail
