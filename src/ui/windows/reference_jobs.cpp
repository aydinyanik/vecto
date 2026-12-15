#include "reference_jobs.hpp"
#include "vecto/core/image_limits.hpp"
#include "vecto/application/long_path.hpp"
#include "vecto/alembic/reader.hpp"
#include "vecto/core/document_intents.hpp"
#include <QtCore/QCryptographicHash>
#include <QtCore/QFile>
#include <QtGui/QRawFont>
#include <algorithm>
#include <array>
#include <fstream>
#include <stdexcept>

namespace vecto::ui::windows {
void ReferenceJob::start(Work work) {
  worker_ = std::jthread([this, work = std::move(work)](std::stop_token stop) {
    ReferenceJobResult result;
    try { result = work(stop); } catch (const std::exception& error) { result.error = error.what(); }
    result.cancelled = stop.stop_requested();
    std::lock_guard lock(mutex_); result_ = std::move(result);
  });
}
std::optional<ReferenceJobResult> ReferenceJob::take() {
  std::optional<ReferenceJobResult> result;
  { std::lock_guard lock(mutex_); result.swap(result_); }
  if (result && worker_.joinable()) worker_.join();
  return result;
}
std::string reference_sha256(const std::filesystem::path& reference, std::stop_token stop) {
  // Collected references can nest past MAX_PATH on Windows.
  const auto path = application::long_path(reference);
  const auto before = std::filesystem::last_write_time(path);
  const auto size = std::filesystem::file_size(path);
  if (size > (64ULL << 30)) throw std::runtime_error("Reference exceeds the 64 GiB scan limit");
  std::ifstream stream(path, std::ios::binary);
  if (!stream) throw std::runtime_error("Cannot read " + core::reference_utf8_path(reference));
  QCryptographicHash hash(QCryptographicHash::Sha256); std::array<char, 1024 * 64> buffer{};
  std::uintmax_t read{};
  while (stream) {
    if (stop.stop_requested()) throw std::runtime_error("Cancelled");
    stream.read(buffer.data(), buffer.size());
    const auto count = stream.gcount(); hash.addData(QByteArrayView(buffer.data(), count)); read += static_cast<std::uintmax_t>(count);
  }
  if (!stream.eof() || read != size || std::filesystem::last_write_time(path) != before)
    throw std::runtime_error("Reference changed during reading");
  return hash.result().toHex().toStdString();
}
core::LinkedFont reference_font(std::string locator, const core::ReferenceUse& use, bool relative, std::stop_token stop) {
  const auto path = core::reference_file_path(locator);
  const auto io = application::long_path(path);
  const auto before = std::filesystem::last_write_time(io);
  const auto size = std::filesystem::file_size(io);
  if (!size || size > (64ULL << 20)) throw std::runtime_error("Font file is empty or exceeds 64 MiB");
  QFile file(QString::fromStdString(core::reference_utf8_path(path)));
  if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot open font file");
  const auto bytes = file.readAll();
  if (stop.stop_requested()) throw std::runtime_error("Cancelled");
  if (static_cast<std::uintmax_t>(bytes.size()) != size || std::filesystem::last_write_time(io) != before)
    throw std::runtime_error("Font changed while reading");
  const QRawFont raw(bytes, 16, QFont::PreferNoHinting);
  if (!raw.isValid() || raw.familyName().isEmpty()) throw std::runtime_error("Unsupported or invalid font file");
  auto resource = std::make_shared<core::TextFontResource>();
  resource->bytes.assign(bytes.begin(), bytes.end());
  const auto digest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString();
  resource->fingerprint = std::stoull(digest.substr(0, 16), nullptr, 16);
  core::LinkedFont result;
  result.family = use.slot; result.style = use.font_style; result.resolved_family = raw.familyName().toUtf8().toStdString();
  result.locator = std::move(locator); result.digest = digest; result.relative_path = relative; result.resource = std::move(resource);
  return result;
}
ReferenceJobResult prepare_references(const core::Document& document, const std::vector<core::ReferencePathEdit>& requests,
                                      bool accept, std::stop_token stop) {
  ReferenceJobResult result;
  std::map<std::string, PreparedImage> images;
  std::map<std::string, core::PreparedSoundAudio> audio;
  std::map<std::string, std::shared_ptr<const core::AlembicSource>> alembics;
  std::map<std::string, core::LinkedFont> fonts;
  std::size_t image_bytes{}, decoded_bytes{}, alembic_bytes{}, font_bytes{};
  for (const auto& request : requests) {
    if (stop.stop_requested()) throw std::runtime_error("Cancelled");
    const auto& use = request.use;
    if (use.kind == core::ReferenceKind::data) {
      // A Data Source relink edits its record; the panel applies it and reloads the data (7).
      result.data_edits.push_back(request);
      continue;
    }
    if (const auto* source = document.raster.find_image(use.owner)) {
      auto next = *source; next.locator = request.locator; next.relative_path = request.relative_path;
      if (source->locator != request.locator) { next.video_source.reset(); next.recording_source.reset(); next.audio_source.reset(); next.gltf_source.reset(); }
      const auto key = request.locator + '\n' + source->digest + '\n' + core::image_decode_settings(*source);
      // A video request's trimming and sequence metadata are owner-specific.
      auto found = images.find(key);
      if (found != images.end() && !next.video) {
        next.digest = found->second.intent.digest; next.original = found->second.intent.original;
        next.interpretation = found->second.intent.interpretation;
        next.gltf_source = found->second.intent.gltf_source;
        result.changes.images.push_back(std::move(next));
      } else {
#ifdef VECTO_LINKED_IMAGES
        auto prepared = ImageLinkJob::prepare(std::move(next), accept, stop, result.pixels);
        if (prepared.intent.original) image_bytes += prepared.intent.original->bytes.size();
        if (image_bytes > core::image_limits::retained_source_budget()) throw std::runtime_error("Prepared images exceed the source budget");
        if (prepared.pixels) {
          const auto pixel_key = core::image_content_key(prepared.intent);
          if (!result.pixels.contains(pixel_key)) decoded_bytes += core::image_pixel_bytes(*prepared.pixels);
          if (decoded_bytes > core::image_limits::decoded_budget()) throw std::runtime_error("Prepared images exceed the decoded pixel budget");
          result.pixels[pixel_key] = prepared.pixels;
        }
        result.changes.images.push_back(prepared.intent); images.emplace(key, std::move(prepared));
#else
        (void)image_bytes; (void)decoded_bytes; throw std::runtime_error("This build does not support linked images");
#endif
      }
    } else if (use.kind == core::ReferenceKind::alembic) {
      const auto* group = document.find_group(use.owner);
      if (!group || !group->alembic) throw std::runtime_error("Alembic owner is missing");
      auto next = *group->alembic; next.locator = request.locator; next.relative_path = request.relative_path;
      auto& alembic_source = alembics[next.locator];
      if (!alembic_source) {
#ifdef VECTO_ALEMBIC
        alembic_source = alembic::read_cameras(core::reference_file_path(next.locator), stop);
        alembic_bytes += alembic_source->bytes;
        if (alembic_bytes > 512ULL * 1024 * 1024) throw std::runtime_error("Prepared Alembic sources exceed 512 MiB");
#else
        (void)alembic_bytes; throw std::runtime_error("This build does not support Alembic");
#endif
      }
      if (!accept && next.fingerprint != alembic_source->fingerprint) throw std::runtime_error("Alembic changed — Reload to accept");
      next.source = alembic_source; next.fingerprint = alembic_source->fingerprint;
      result.changes.alembic.emplace_back(use.owner, std::move(next));
    } else if (use.kind == core::ReferenceKind::font) {
      auto found = fonts.find(request.locator);
      auto next = found == fonts.end() ? reference_font(request.locator, use, request.relative_path, stop) : found->second;
      if (found == fonts.end()) {
        font_bytes += next.resource->bytes.size();
        if (font_bytes > 512ULL * 1024 * 1024) throw std::runtime_error("Prepared font files exceed 512 MiB");
        fonts.emplace(request.locator, next);
      }
      next.family = use.slot; next.style = use.font_style; next.relative_path = request.relative_path;
      if (!accept) {
        const auto* text = document.find_text(use.owner);
        if (!text) throw std::runtime_error("Font owner is missing");
        const auto old = std::ranges::find_if(text->linked_fonts, [&](const auto& font) { return font.family == use.slot && font.style == use.font_style; });
        if (old == text->linked_fonts.end() || old->digest != next.digest) throw std::runtime_error("Font file changed — Reload to accept");
      }
      result.changes.fonts.emplace_back(use, std::move(next));
    } else {
      const auto* owner = document.find_sound(use.owner);
      if (!owner) throw std::runtime_error("Sound owner is missing");
      auto audio_source = owner->sound_audio.source; audio_source.locator = request.locator; audio_source.relative_path = request.relative_path;
      auto found = audio.find(request.locator);
      auto prepared = found == audio.end() ? core::prepare_sound_audio(audio_source, accept, stop) : found->second;
      if (!prepared.error.empty() || !prepared.data) throw std::runtime_error(prepared.error.empty() ? "Unable to load audio" : prepared.error);
      if (!accept && prepared.source.fingerprint != audio_source.fingerprint) throw std::runtime_error("Audio changed — Reload to accept");
      if (found == audio.end()) audio.emplace(request.locator, prepared);
      prepared.source.relative_path = request.relative_path;
      result.changes.audio.emplace_back(use.owner, std::move(prepared));
    }
  }
  return result;
}
} // namespace vecto::ui::windows
