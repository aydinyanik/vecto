#include "reference_jobs.hpp"
#include "vecto/alembic/reader.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/gltf_source.hpp"
#include <QtCore/QCryptographicHash>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace vecto::ui::windows {
std::vector<std::filesystem::path> reference_files(const core::Document& document, const core::ExternalReference& row) {
  const auto path = core::reference_file_path(row.locator);
  if (row.kind == core::ReferenceKind::gltf) {
    const auto* image = row.uses.empty() ? nullptr : document.raster.find_image(row.uses.front().owner);
    if (!image || !image->gltf) throw std::runtime_error("Invalid glTF reference owner");
    auto source = image->gltf_source;
    if (!source) {
      const core::ResourceBudget budget{512ULL << 20};
      source = core::load_gltf_source(path, budget);
      std::vector<std::filesystem::path> files;
      for (const auto& dependency : source->dependencies) files.push_back(core::reference_file_path(dependency));
      return files;
    }
    const auto original = core::reference_file_path(image->locator).parent_path();
    std::vector<std::filesystem::path> files;
    for (const auto& dependency : source->dependencies)
      files.push_back((path.parent_path() / core::reference_file_path(dependency).lexically_relative(original)).lexically_normal());
    return files;
  }
  if (row.kind != core::ReferenceKind::sequence) {
    std::vector<std::filesystem::path> files{path};
    if (!row.uses.empty()) if (const auto* image = document.raster.find_image(row.uses.front().owner); image && image->video && !image->video->take_id.empty()) {
      files.push_back(path.parent_path() / "take.json"); files.push_back(path.parent_path() / "video.input");
    }
    return files;
  }
  const auto* image = row.uses.empty() ? nullptr : document.raster.find_image(row.uses.front().owner);
  if (!image || !image->video || !image->video->editorial || !image->video->editorial->sequence) throw std::runtime_error("Invalid sequence owner");
  const auto& s = *image->video->editorial->sequence;
  const auto count = std::ceil(image->video->duration_seconds * s.rate / s.frame_step - 1e-9);
  if (count <= 0 || count > 10000) throw std::runtime_error("Invalid sequence length");
  std::vector<std::filesystem::path> files;
  for (std::int64_t i = 0; i < static_cast<std::int64_t>(count); ++i) {
    const auto frame = std::int64_t(s.start_frame) + i * s.frame_step;
    std::ostringstream name; name << s.prefix;
    if (frame < 0) name << '-' << std::setw(std::max(0, s.padding - 1)) << std::setfill('0') << -frame;
    else name << std::setw(s.padding) << std::setfill('0') << frame;
    name << s.suffix; files.push_back(path / core::reference_file_path(name.str()));
  }
  return files;
}
std::string reference_digest(const core::Document& document, const core::ExternalReference& row, std::stop_token stop) {
  // Sound objects use the WAV loader's typed fingerprint; editorial audio uses SHA-256.
  if (row.kind == core::ReferenceKind::audio && !row.uses.empty() && document.find_sound(row.uses.front().owner))
    return core::sound_audio_fingerprint(row.locator, stop);
  if (row.kind == core::ReferenceKind::alembic) {
#ifdef VECTO_ALEMBIC
    return alembic::fingerprint(core::reference_file_path(row.locator));
#else
    throw std::runtime_error("This build does not support Alembic");
#endif
  }
  if (row.kind != core::ReferenceKind::sequence && row.kind != core::ReferenceKind::gltf) return reference_sha256(core::reference_file_path(row.locator), stop);
  QCryptographicHash hash(QCryptographicHash::Sha256);
  for (const auto& file : reference_files(document, row)) {
    const auto digest = reference_sha256(file, stop); hash.addData(QByteArrayView(digest.data(), static_cast<qsizetype>(digest.size())));
  }
  return hash.result().toHex().toStdString();
}
ReferenceJobResult scan_references(const core::Document& document, const std::vector<core::ExternalReference>& rows,
    const ReferenceHealthMap& cached, const std::set<std::string>& families, const ReferenceFontResources& fonts, std::stop_token stop) {
  ReferenceJobResult result;
  for (const auto& row : rows) {
    if (stop.stop_requested()) break;
    auto& health = result.health[row.key];
    if (row.kind == core::ReferenceKind::font && row.locator.empty()) {
      const auto& family = row.uses.front().slot;
      health.state = families.contains(family) ? ReferenceState::available : ReferenceState::substituted;
      std::set<std::string> resolved;
      for (const auto& use : row.uses) if (const auto found = fonts.find(use.owner.text()); found != fonts.end())
        for (const auto& alias : found->second.family_aliases) if (alias.requested == family) resolved.insert(alias.resolved);
      health.message = "Requested: " + family + " · " + row.uses.front().font_style + " · Resolved: ";
      if (!resolved.empty()) health.state = ReferenceState::available;
      for (const auto& name : resolved) { health.message += name + " "; if (name != family) health.state = ReferenceState::substituted; }
      if (resolved.empty()) health.message += health.state == ReferenceState::available ? family : "Fallback (requested family unavailable)";
      continue;
    }
    if (row.kind == core::ReferenceKind::data && row.locator.empty()) {
      // A URL source (DATA-001b) has no file to check; it shows its saved data.
      health.state = ReferenceState::available;
      health.message = row.details;
      continue;
    }
    try {
      std::string stamp;
      for (const auto& path : reference_files(document, row)) {
        if (stop.stop_requested()) break;
        if (!std::filesystem::is_regular_file(path)) {
          health.state = ReferenceState::missing; health.message = "Missing: " + core::reference_utf8_path(path); break;
        }
        stamp += core::reference_utf8_path(path) + ':' + std::to_string(std::filesystem::file_size(path)) + ':' +
            std::to_string(std::filesystem::last_write_time(path).time_since_epoch().count()) + '\n';
      }
      if (health.state == ReferenceState::missing) continue;
      if (const auto previous = cached.find(row.key); previous != cached.end() && previous->second.stamp == stamp) {
        health = previous->second; continue;
      }
      const auto digest = reference_digest(document, row, stop);
      health.stamp = stamp;
      health.state = digest == row.digest ? ReferenceState::available : ReferenceState::changed;
      health.message = health.state != ReferenceState::changed ? row.details
          : row.kind == core::ReferenceKind::data ? "File changed — Reload"
                                                  : "Source changed — Reload to accept; accepted source retained";
      if (!row.uses.empty()) if (const auto* image = document.raster.find_image(row.uses.front().owner); image && image->video && !image->video->input_digest.empty()) {
        const auto directory = core::reference_file_path(row.locator).parent_path();
        QFile manifest(QString::fromStdString(core::reference_utf8_path(directory / "take.json")));
        if (!manifest.open(QIODevice::ReadOnly) || manifest.size() > 16384) throw std::runtime_error("Cannot read recording manifest");
        const auto metadata = QJsonDocument::fromJson(manifest.readAll()).object();
        const bool valid = metadata["format"].toString() == "vecto-recording" && metadata["version"].toInt() == 2 &&
            metadata["take_id"].toString().toStdString() == image->video->take_id && metadata["input"].toString() == "video.input" &&
            metadata["video"].toString().toUtf8().toStdString() == core::reference_utf8_path(core::reference_file_path(row.locator).filename()) &&
            metadata["video_sha256"].toString().toStdString() == image->digest &&
            metadata["input_sha256"].toString().toStdString() == image->video->input_digest &&
            metadata["cursor_baked"].toBool() == image->video->cursor_baked;
        if (!valid || reference_sha256(directory / "video.input", stop) != image->video->input_digest) {
          health.state = ReferenceState::changed; health.message = "Recording input changed — relink a complete take";
        }
      }
      if (row.kind == core::ReferenceKind::font && health.state == ReferenceState::available) {
        for (const auto& use : row.uses) if (const auto* text = document.find_text(use.owner))
          for (const auto& font : text->linked_fonts) if (font.family == use.slot && font.style == use.font_style && !font.resource) {
            health.state = ReferenceState::error; health.message = "Font bytes are not loaded — Reload to retry";
          }
      }
    } catch (const std::exception& error) { health.state = ReferenceState::error; health.message = error.what(); }
  }
  return result;
}
} // namespace vecto::ui::windows
