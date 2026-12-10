#include "reference_jobs.hpp"
#include "media_source_resources.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/application/long_path.hpp"
#include <QtCore/QCryptographicHash>
#include <QtGui/QRawFont>
#include <algorithm>
#include <array>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace vecto::ui::windows {
namespace {
bool matching_identity(const core::ExternalReference& row, const std::string& digest) {
  if (row.kind != core::ReferenceKind::alembic) return digest == row.digest;
  // Alembic fingerprints also contain mtime; relocation may change only that component.
  const auto a = digest.find(':'), b = row.digest.find(':');
  return a != std::string::npos && b != std::string::npos && digest.substr(0, a) == row.digest.substr(0, b) &&
      digest.substr(digest.rfind(':')) == row.digest.substr(row.digest.rfind(':'));
}
void copy_checked(const std::filesystem::path& source, const std::filesystem::path& target, std::stop_token stop) {
  copy_reference_source(source, target, stop);
}
}
ReferenceJobResult find_references(const core::Document& document, const std::vector<core::ExternalReference>& rows,
    const std::filesystem::path& folder, std::stop_token stop) {
  std::vector<std::filesystem::path> files, directories{folder};
  std::error_code error;
  for (std::filesystem::recursive_directory_iterator it(folder, std::filesystem::directory_options::skip_permission_denied, error), end;
       it != end; it.increment(error)) {
    if (stop.stop_requested()) throw std::runtime_error("Cancelled");
    if (error) { error.clear(); continue; }
    if (files.size() + directories.size() >= 100000) throw std::runtime_error("Search exceeds 100000 entries — choose a smaller folder");
    if (it->is_directory(error)) directories.push_back(it->path());
    else if (it->is_regular_file(error)) files.push_back(it->path());
  }
  ReferenceJobResult result; std::map<std::string, std::string> hashes;
  for (const auto& row : rows) {
    if (row.locator.empty()) continue;
    ReferenceMatch match; match.reference = row;
    const auto original = core::reference_file_path(row.locator);
    const auto& pool = row.kind == core::ReferenceKind::sequence ? directories : files;
    std::vector<std::filesystem::path> ordered;
    for (const auto& file : pool) if (file.filename() == original.filename()) ordered.push_back(file);
    for (const auto& file : pool) if (file.filename() != original.filename() && (row.kind == core::ReferenceKind::sequence || file.extension() == original.extension())) ordered.push_back(file);
    std::vector<std::string> named;
    for (const auto& file : ordered) {
      if (stop.stop_requested()) throw std::runtime_error("Cancelled");
      const auto path = core::reference_utf8_path(file);
      if (file.filename() == original.filename()) named.push_back(path);
      try {
        auto candidate = row; candidate.locator = path;
        const auto key = std::to_string(static_cast<int>(row.kind)) + '\n' + path + '\n' + row.digest;
        auto found = hashes.find(key);
        if (found == hashes.end()) found = hashes.emplace(key, reference_digest(document, candidate, stop)).first;
        if (matching_identity(row, found->second)) match.candidates.push_back(path);
      } catch (const std::exception&) { if (stop.stop_requested()) throw; }
    }
    match.exact = !match.candidates.empty();
    if (!match.exact) match.candidates = std::move(named);
    std::ranges::sort(match.candidates);
    result.matches.push_back(std::move(match));
  }
  return result;
}
ReferenceJobResult collect_references(const core::Document& document, const std::filesystem::path& folder,
    const ReferenceFontResources& fonts, std::stop_token stop) {
  const auto complete_fonts = complete_reference_fonts(document, fonts, stop);
  // Collected files nest deep below the destination; file operations use the long-path form,
  // while the paths recorded in the document keep their ordinary form.
  using application::long_path;
  const auto root = folder / ("Assets-" + core::make_uuid_v7().text());
  if (!std::filesystem::create_directory(long_path(root))) throw std::runtime_error("Cannot create asset folder");
  try {
    std::vector<core::ReferencePathEdit> requests;
    std::size_t index{}; std::uintmax_t bytes{};
    for (const auto& row : core::external_references(document)) {
      if (row.locator.empty()) continue;
      if (reference_digest(document, row, stop) != row.digest) throw std::runtime_error("Changed asset: " + row.name + ". Reload it before collection.");
      std::ostringstream name; name << std::setw(4) << std::setfill('0') << ++index;
      const auto destination = root / name.str(); std::filesystem::create_directory(long_path(destination));
      const auto files = reference_files(document, row);
      auto base = core::reference_file_path(row.locator).parent_path();
      if (row.kind == core::ReferenceKind::gltf) for (const auto& file : files) {
        while (!base.empty() && file.lexically_relative(base).generic_string().starts_with("../")) base = base.parent_path();
        if (base.empty()) throw std::runtime_error("glTF resources have no common collection directory");
      }
      for (const auto& file : files) {
        bytes += std::filesystem::file_size(file);
        if (bytes > (64ULL << 30)) throw std::runtime_error("Collected assets exceed 64 GiB");
        const auto copy = destination / (row.kind == core::ReferenceKind::gltf ? file.lexically_relative(base) : file.filename());
        std::filesystem::create_directories(long_path(copy.parent_path()));
        copy_checked(file, long_path(copy), stop);
      }
      const auto target = row.kind == core::ReferenceKind::sequence ? destination : destination / (row.kind == core::ReferenceKind::gltf ? core::reference_file_path(row.locator).lexically_relative(base) : core::reference_file_path(row.locator).filename());
      for (const auto& use : row.uses) requests.push_back({use, core::reference_utf8_path(target), true});
    }
    auto result = prepare_references(document, requests, false, stop);
    const auto font_folder = root / "Fonts"; std::filesystem::create_directory(long_path(font_folder));
    std::map<std::string, std::string> font_files;
    for (const auto& text : document.texts()) {
      const auto found = complete_fonts.find(text.id.text());
      if (found == complete_fonts.end() || found->second.blobs.empty()) {
        if (!text.content.empty() && text.linked_fonts.empty()) throw std::runtime_error("Font bytes unavailable for " + text.name + "; evaluate this text before collecting");
        continue;
      }
      for (const auto& resource : found->second.blobs) {
        if (stop.stop_requested()) throw std::runtime_error("Cancelled");
        const auto data = QByteArray::fromRawData(reinterpret_cast<const char*>(resource->bytes.data()), static_cast<qsizetype>(resource->bytes.size()));
        const QRawFont raw(data, 16, QFont::PreferNoHinting);
        if (!raw.isValid()) throw std::runtime_error("Unable to identify accepted font for collection");
        const auto digest = QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex().toStdString();
        auto stored = font_files.find(digest);
        if (stored == font_files.end()) {
          const auto extension = data.startsWith("OTTO") ? ".otf" : data.startsWith("ttcf") ? ".ttc" : ".ttf";
          const auto path = font_folder / (digest + extension);
          std::ofstream output(long_path(path), std::ios::binary); output.write(data.constData(), data.size()); output.flush();
          if (!output) throw std::runtime_error("Cannot write collected font");
          stored = font_files.emplace(digest, core::reference_utf8_path(path)).first;
        }
        const auto resolved = raw.familyName().toUtf8().toStdString();
        std::set<std::pair<std::string, std::string>> requests_for_font{{resolved, raw.styleName().toUtf8().toStdString()}};
        for (const auto& alias : found->second.family_aliases) if (alias.resolved == resolved)
          requests_for_font.emplace(alias.requested, raw.styleName().toUtf8().toStdString());
        for (const auto& request : core::reference_font_requests(document, text)) {
          auto requested_family = request.first;
          for (const auto& alias : found->second.family_aliases)
            if (alias.requested == request.first) requested_family = alias.resolved;
          if (requested_family == resolved) requests_for_font.insert(request);
        }
        for (const auto& [family, style] : requests_for_font) {
          core::ReferenceUse use{text.id, core::ReferenceKind::font, family, style.empty() ? "Regular" : style};
          core::LinkedFont link;
          link.family = family; link.style = use.font_style; link.resolved_family = resolved;
          link.locator = stored->second; link.digest = digest; link.relative_path = true; link.resource = resource;
          const auto existing = std::ranges::find_if(result.changes.fonts, [&](const auto& entry) { return entry.first == use; });
          if (existing == result.changes.fonts.end()) result.changes.fonts.emplace_back(use, std::move(link));
          else if (existing->second.locator.starts_with(core::reference_utf8_path(font_folder)) &&
                   style == raw.styleName().toUtf8().toStdString()) existing->second = std::move(link);
        }
      }
    }
    result.collected_folder = core::reference_utf8_path(root); return result;
  } catch (...) { std::error_code ignored; std::filesystem::remove_all(long_path(root), ignored); throw; }
}
} // namespace vecto::ui::windows
