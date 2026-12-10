#include "asset_library_resources.hpp"
#include "asset_pack_archive.hpp"
#include "native_asset_resources.hpp"
#include "vecto/application/long_path.hpp"
#include "vecto/core/document_codec.hpp"
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QUrl>
#include <QtCore/QXmlStreamReader>
#include <QtCore/QXmlStreamWriter>
#include <array>
#include <algorithm>
#include <map>
#include <stdexcept>

namespace vecto::ui::windows {
namespace {
QString text(const std::filesystem::path& path) { return QString::fromStdU16String(path.u16string()); }
void check(std::stop_token stop) { if (stop.stop_requested()) throw std::runtime_error("Library exchange cancelled"); }
void copy(const std::filesystem::path& from, const std::filesystem::path& to, std::stop_token stop) {
  // Collected resources can nest past MAX_PATH on Windows; QFile handles that itself.
  const auto source = application::long_path(from);
  const auto size = std::filesystem::file_size(source);
  const auto modified = std::filesystem::last_write_time(source);
  if (size > 1152ULL * 1024 * 1024) throw std::runtime_error("Library resource exceeds the source size limit");
  QFile input(text(from)), output(text(to));
  if (!input.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly)) throw std::runtime_error("Cannot copy library resource");
  std::array<char, 64 * 1024> buffer{};
  std::uint64_t copied{};
  while (copied < size) {
    check(stop);
    const auto count = input.read(buffer.data(), static_cast<qint64>(std::min<std::uint64_t>(buffer.size(), size - copied)));
    if (count <= 0 || output.write(buffer.data(), count) != count) throw std::runtime_error("Cannot copy library resource");
    copied += static_cast<std::uint64_t>(count);
  }
  if (!output.flush() || size != std::filesystem::file_size(source) || modified != std::filesystem::last_write_time(source))
    throw std::runtime_error("Library resource changed during export");
}

class SvgResources final {
 public:
  SvgResources(std::filesystem::path directory, std::stop_token stop) : directory_(std::move(directory)), stop_(stop) {}
  void write(const std::filesystem::path& source, const std::filesystem::path& resources,
      const std::filesystem::path& target, unsigned depth = 0) {
    check(stop_);
    if (depth > 32) throw std::runtime_error("SVG resource nesting exceeds the library limit");
    QFile input(text(source));
    if (!input.open(QIODevice::ReadOnly) || input.size() > 64 * 1024 * 1024) throw std::runtime_error("Cannot read library SVG");
    auto bytes = input.readAll();
    if (bytes.startsWith(QByteArray::fromHex("1f8b"))) bytes = inflate_asset_gzip(bytes, 64 * 1024 * 1024, stop_);
    QXmlStreamReader reader(bytes);
    QByteArray result; QXmlStreamWriter writer(&result);
    bool style{};
    while (!reader.atEnd()) {
      check(stop_); reader.readNext();
      if (reader.isStartElement()) {
        style = reader.name() == u"style";
        writer.writeStartElement(reader.qualifiedName().toString());
        for (const auto& ns : reader.namespaceDeclarations()) {
          if (ns.prefix().isEmpty()) writer.writeDefaultNamespace(ns.namespaceUri().toString());
          else writer.writeNamespace(ns.namespaceUri().toString(), ns.prefix().toString());
        }
        for (const auto& attribute : reader.attributes()) {
          if (attribute.qualifiedName() == u"xml:base")
            throw std::runtime_error("Resolve the SVG's xml:base paths before exporting this asset");
          auto value = attribute.value().toString();
          if (attribute.name() == u"href" && reader.name() != u"a") value = resource(value, resources, target, depth);
          else value = css(value, resources, target, depth);
          writer.writeAttribute(attribute.qualifiedName().toString(), value);
        }
      } else if (reader.isCharacters() && style) {
        writer.writeCharacters(css(reader.text().toString(), resources, target, depth));
      } else {
        if (reader.isProcessingInstruction() && reader.processingInstructionTarget() == u"xml-stylesheet")
          throw std::runtime_error("Embed the SVG's external stylesheet before exporting this asset");
        writer.writeCurrentToken(reader);
        if (reader.isEndElement()) style = false;
      }
      if (result.size() > 64 * 1024 * 1024) throw std::runtime_error("Packaged SVG exceeds the source size limit");
    }
    if (reader.hasError() || writer.hasError()) throw std::runtime_error("Cannot package invalid SVG");
    budget(static_cast<std::uintmax_t>(result.size()));
    QFile output(text(target));
    if (!output.open(QIODevice::WriteOnly) || output.write(result) != result.size() || !output.flush())
      throw std::runtime_error("Cannot write portable SVG");
  }

 private:
  void budget(std::uintmax_t size) {
    if (size > 64ULL * 1024 * 1024 * 1024 - bytes_) throw std::runtime_error("SVG resources exceed the library size limit");
    bytes_ += size;
  }
  QString resource(const QString& value, const std::filesystem::path& base, const std::filesystem::path& target, unsigned depth) {
    const auto trimmed = value.trimmed();
    if (trimmed.isEmpty() || trimmed.startsWith('#') || trimmed.startsWith("data:", Qt::CaseInsensitive)) return value;
    const QUrl url(trimmed);
    if (!url.isValid() || (!url.isRelative() && !url.isLocalFile()) || url.hasQuery())
      throw std::runtime_error("SVG has an external resource that cannot be packaged: " + trimmed.toStdString());
    auto path = std::filesystem::path((url.isLocalFile() ? url.toLocalFile() : url.path(QUrl::FullyDecoded)).toStdU16String());
    if (path.is_relative()) path = base / path;
    path = std::filesystem::canonical(path);
    auto found = copied_.find(path);
    if (found == copied_.end()) {
      if (copied_.size() >= 10000) throw std::runtime_error("SVG has too many external resources");
      auto extension = text(path.extension()).toLower();
      const bool svg = extension == ".svg" || extension == ".svgz";
      if (svg) extension = ".svg";
      const auto destination = directory_ / "resources" / (core::make_uuid_v7().text() + extension.toStdString());
      std::filesystem::create_directories(destination.parent_path());
      found = copied_.emplace(path, destination).first;
      if (svg) write(path, path.parent_path(), destination, depth + 1);
      else { budget(std::filesystem::file_size(path)); copy(path, destination, stop_); }
    }
    const auto relative = text(found->second.lexically_relative(target.parent_path()));
    auto result = QUrl::toPercentEncoding(QString(relative).replace('\\', '/'), "/");
    if (url.hasFragment()) result += '#' + QUrl::toPercentEncoding(url.fragment());
    return QString::fromLatin1(result);
  }
  QString css(QString value, const std::filesystem::path& base, const std::filesystem::path& target, unsigned depth) {
    if (value.contains("@import", Qt::CaseInsensitive)) throw std::runtime_error("Embed SVG CSS imports before exporting this asset");
    static const QRegularExpression urls(R"(url\(\s*(['"]?)(.*?)\1\s*\))", QRegularExpression::CaseInsensitiveOption);
    auto matches = urls.globalMatch(value);
    struct Replacement { qsizetype start, size; QString text; };
    std::vector<Replacement> replacements;
    while (matches.hasNext()) {
      const auto match = matches.next();
      replacements.push_back({match.capturedStart(2), match.capturedLength(2), resource(match.captured(2), base, target, depth)});
    }
    for (auto it = replacements.rbegin(); it != replacements.rend(); ++it) value.replace(it->start, it->size, it->text);
    return value;
  }
  std::filesystem::path directory_;
  std::stop_token stop_;
  std::map<std::filesystem::path, std::filesystem::path> copied_;
  std::uintmax_t bytes_{};
};
}  // namespace

void prepare_portable_asset(const application::LibraryAsset& asset, const std::filesystem::path& target, std::stop_token stop) {
  check(stop);
  if (asset.is_template()) {
    application::NativeAsset native;
    if (const auto read = core::DocumentCodec::read(asset.file, native.document); !read.ok) throw std::runtime_error(read.message);
    (void)collect_native_resources(native, target.parent_path(), stop);
    if (const auto saved = core::DocumentCodec::write_atomic(target, native.document); !saved.ok) throw std::runtime_error(saved.message);
  } else if (text(asset.file.extension()).compare(".svg", Qt::CaseInsensitive) == 0 ||
             text(asset.file.extension()).compare(".svgz", Qt::CaseInsensitive) == 0) {
    SvgResources(target.parent_path(), stop).write(asset.file, asset.resource_directory, target);
  } else copy(asset.file, target, stop);
}
}  // namespace vecto::ui::windows
