#include "asset_pack_artwork.hpp"
#include <QtCore/QCryptographicHash>
#include <QtCore/QRegularExpression>
#include <QtCore/QSet>
#include <QtCore/QXmlStreamReader>
#include <QtCore/QXmlStreamWriter>
#include <cmath>
#include <stdexcept>

namespace vecto::ui::windows::icon_pack_detail {
namespace {
void require(bool value) { if (!value) throw std::runtime_error("Icon artwork is not supported self-contained SVG"); }
QString label(QString value) {
  value.replace('_', '-'); value.replace("--", "-");
  return value;
}
QString title(QString value) { if (!value.isEmpty()) value[0] = value[0].toUpper(); return value; }
}  // namespace

QByteArray normalize_svg(const QByteArray& bytes) {
  require(!bytes.isEmpty() && bytes.size() <= 1024 * 1024);
  QXmlStreamReader xml(bytes);
  QByteArray output;
  QXmlStreamWriter writer(&output);
  static const QSet<QString> elements{"svg", "g", "path", "rect", "circle", "ellipse", "line", "polyline", "polygon",
      "defs", "clipPath", "mask", "linearGradient", "radialGradient", "stop", "use", "title", "desc", "metadata",
      "switch", "image", "pattern", "filter", "feColorMatrix", "feFlood", "feGaussianBlur", "feOffset", "feBlend"};
  int depth{};
  bool root{};
  while (!xml.atEnd()) {
    xml.readNext();
    // Historical official SVG exports have an external SVG 1.1 declaration. Qt
    // does not fetch it; discard it and reject custom/internal entity definitions.
    if (xml.isDTD()) { require(!root && xml.entityDeclarations().empty()); continue; }
    require(!xml.isEntityReference() && !xml.isProcessingInstruction());
    if (xml.isStartElement()) {
      const auto name = xml.name().toString();
      if (name == "foreignObject" && xml.attributes().value("requiredExtensions") == u"http://ns.adobe.com/AdobeIllustrator/10.0/") {
        // Empty Illustrator bookkeeping precedes Carbon's ordinary vector fallback.
        require(depth > 0 && !xml.readNextStartElement() && xml.isEndElement());
        continue;
      }
      require(elements.contains(name) && (xml.namespaceUri().isEmpty() || xml.namespaceUri() == u"http://www.w3.org/2000/svg"));
      for (const auto& attribute : xml.attributes()) {
        const auto key = attribute.name().toString(), value = attribute.value().toString();
        require(!key.startsWith("on", Qt::CaseInsensitive) && key != "base");
        if (key == "href") require(value.startsWith('#') || (name == "image" && value.startsWith("data:image/png;base64,")));
        if (value.contains("url(", Qt::CaseInsensitive)) {
          auto paint = value;
          paint.remove(QRegularExpression("url\\(\\s*['\"]?#[A-Za-z0-9_.:-]+['\"]?\\s*\\)", QRegularExpression::CaseInsensitiveOption));
          require(!paint.contains("url(", Qt::CaseInsensitive));
        }
      }
      if (!root) {
        require(name == "svg"); root = true;
        auto viewbox = xml.attributes().value("viewBox").toString();
        if (viewbox.isEmpty()) viewbox = "0 0 " + xml.attributes().value("width").toString() + ' ' + xml.attributes().value("height").toString();
        const auto parts = viewbox.split(QRegularExpression("[\\s,]+"), Qt::SkipEmptyParts);
        require(parts.size() == 4);
        for (int i = 0; i < 4; ++i) {
          bool ok{}; const auto value = parts[i].toDouble(&ok);
          require(ok && std::isfinite(value) && std::abs(value) <= 16384 && (i < 2 || value > 0));
        }
        writer.writeStartElement("svg"); writer.writeDefaultNamespace("http://www.w3.org/2000/svg");
        for (const auto& attribute : xml.attributes()) {
          if (attribute.name() != u"width" && attribute.name() != u"height" && attribute.name() != u"viewBox") writer.writeAttribute(attribute);
        }
        writer.writeAttribute("viewBox", viewbox); writer.writeAttribute("width", parts[2]); writer.writeAttribute("height", parts[3]);
      } else {
        require(depth > 0);
        if (name == "switch") { writer.writeStartElement("g"); writer.writeAttributes(xml.attributes()); }
        else writer.writeCurrentToken(xml);
      }
      ++depth;
    } else if (xml.isEndElement()) {
      require(depth > 0); --depth; writer.writeEndElement();
    } else if (root && depth > 0 && (xml.isCharacters() || xml.isComment())) writer.writeCurrentToken(xml);
  }
  require(root && depth == 0 && !xml.hasError());
  return output;
}

void append_icon(PreparedIconPack& pack, const QString& identity, const QString& name, const QString& variant, const QByteArray& svg) {
  if (name.isEmpty() || pack.icons.size() >= 100000) throw std::runtime_error("Invalid icon catalog identity/count");
  const auto key = QCryptographicHash::hash(identity.toUtf8(), QCryptographicHash::Sha256).toHex().toStdString();
  auto style = variant;
  const auto normalized = normalize_svg(svg);
  if (normalized.contains("<image")) style += " · Embedded image";
  if (normalized.contains("<filter")) style += " · Filter effects";
  pack.icons.push_back({"icon-" + key, normalized.toStdString(), label(name).toStdString(), style.toStdString()});
}

void append_svg_file(PreparedIconPack& pack, const QString& path, const QByteArray& bytes) {
  if (!path.endsWith(".svg", Qt::CaseInsensitive)) return;
  const auto& id = pack.pack.release.id;
  QString prefix;
  if (id == "carbon" || id == "framework7" || id == "material-design" || id == "mingcute") prefix = "package/svg/";
  else if (id == "fluent" || id == "iconoir" || id == "lucide" || id == "tabler") prefix = "package/icons/";
  else if (id == "font-awesome") prefix = "package/svgs/";
  else if (id == "health") prefix = "package/public/icons/svg/";
  else if (id == "hero") prefix = "package/";
  else if (id == "ion") prefix = "package/dist/svg/";
  else if (id == "mynaui") prefix = path.startsWith("package/icons-solid/") ? "package/icons-solid/" : "package/icons/";
  else if (id == "phosphor") prefix = "package/assets/";
  else if (id == "typicons") prefix = "package/src/svg/";
  else if (id == "themify") prefix = "themify-icons/SVG/";
  else return;
  if (!path.startsWith(prefix)) return;
  auto relative = path.mid(prefix.size()).chopped(4);
  const auto parts = relative.split('/');
  QString name = parts.back(), variant;
  if (id == "fluent") {
    static const QRegularExpression pattern("^(.+)_([0-9]+)_(regular|filled|light|color)$");
    const auto match = pattern.match(name);
    require(match.hasMatch()); name = match.captured(1);
    variant = match.captured(2) + " · " + title(match.captured(3));
    if (parts.size() > 1) variant += " · " + parts.front();
  } else if (id == "hero") {
    if (parts.size() != 3 || (parts[0] != "16" && parts[0] != "20" && parts[0] != "24")) return;
    variant = parts[0] + " · " + title(parts[1]);
  } else if (id == "font-awesome" || id == "health" || id == "iconoir" || id == "phosphor" || id == "tabler") {
    require(parts.size() >= 2); variant = title(parts.front());
    if (id == "phosphor" && parts.front() != "regular" && name.endsWith('-' + parts.front())) name.chop(parts.front().size() + 1);
  } else if (id == "carbon") {
    variant = parts.size() > 1 ? parts.front() : "Native size";
    if (parts.size() > 2) name = parts[1] + '-' + name;
  } else if (id == "mynaui") variant = prefix.contains("icons-solid") ? "Solid" : "Outline";
  else if (id == "mingcute" || id == "framework7" || id == "ion") {
    const QStringList suffixes = id == "ion" ? QStringList{"-outline", "-sharp"} :
        id == "mingcute" ? QStringList{"_fill", "_line"} : QStringList{"_fill"};
    variant = id == "ion" ? "Filled" : id == "mingcute" ? "Original" : "Outline";
    for (const auto& suffix : suffixes) if (name.endsWith(suffix)) {
      name.chop(suffix.size()); variant = title(suffix.mid(1)); break;
    }
  } else variant = "Regular";
  append_icon(pack, path, name, variant, bytes);
}
}  // namespace vecto::ui::windows::icon_pack_detail
