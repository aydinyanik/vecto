#include "output_resources.hpp"
#include "../windows/image_link_job.hpp"
#include "../windows/reference_jobs.hpp"
#include "vecto/application/output.hpp"
#include "vecto/core/artboard_dependencies.hpp"
#include "vecto/core/data_source_commands.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/editor.hpp"
#include "vecto/core/image_limits.hpp"
#include "vecto/core/references.hpp"
#include <QtGui/QGuiApplication>
#include <algorithm>
#include <stdexcept>
#include <unordered_set>

namespace vecto::ui::desktop {
namespace {
void cancelled(std::stop_token stop) {
  if (stop.stop_requested()) throw std::runtime_error("Output resource preparation cancelled");
}
}

std::unique_ptr<core::Editor> prepare_output_editor(core::Document document,
    std::span<const core::Uuid> targets, std::stop_token stop) {
  if (!qobject_cast<QGuiApplication*>(QCoreApplication::instance()))
    throw std::runtime_error("Output resource preparation requires the offscreen GUI resource runtime");
  if (targets.empty() || targets.size() > 32)
    throw std::runtime_error("Output requires 1–32 artboard / render setting targets");
  std::unordered_set<core::Uuid> required;
  for (const auto& target : targets) {
    cancelled(stop);
    if (!document.find_artboard(target)) throw std::runtime_error("The output artboard is unavailable");
    const auto dependencies = core::artboard_dependencies(document, target);
    required.insert(dependencies.begin(), dependencies.end());
  }
  const auto selected = [&](const core::Uuid& owner) {
    const auto* board = document.owning_artboard(owner);
    return (board && required.contains(board->id)) || required.contains(owner);
  };

  windows::ImageLinkJob::Cache pixels;
  windows::ImageLinkJob::SourceMemo sources;
  std::unordered_set<const core::ImageOriginal*> originals;
  std::size_t source_bytes{}, pixel_bytes{};
  // SourceMemo shares encoded bytes and their digest, while each layer retains its
  // own decoded content key. Resource loading is independent of editing locks.
  const auto images = document.raster.images();
  for (const auto& image : images) {
    if (!selected(image.id)) continue;
    cancelled(stop);
    if (image.digest.empty()) throw std::runtime_error("Image has no accepted source identity: " + image.name);
    std::optional<std::filesystem::file_time_type> stream_stamp;
    std::uintmax_t stream_size{};
    if (image.streamed && !image.video) {
      const auto path = core::reference_file_path(image.locator);
      stream_stamp = std::filesystem::last_write_time(path);
      stream_size = std::filesystem::file_size(path);
      if (windows::reference_sha256(path, stop) != image.digest)
        throw std::runtime_error("Changed scan; use Update Image or Relink to accept: " + image.locator);
    }
    auto prepared = windows::ImageLinkJob::prepare(image, false, stop, pixels, &sources);
    if (stream_stamp) {
      const auto path = core::reference_file_path(image.locator);
      if (*stream_stamp != std::filesystem::last_write_time(path) || stream_size != std::filesystem::file_size(path))
        throw std::runtime_error("Scan changed during output resource preparation: " + image.locator);
    }
    if (prepared.intent.digest != image.digest || bool(prepared.intent.video) != bool(image.video))
      throw std::runtime_error("Image source identity or media kind changed: " + image.name);
    if (prepared.intent.original && originals.insert(prepared.intent.original.get()).second)
      source_bytes += prepared.intent.original->bytes.size();
    if (source_bytes > core::image_limits::retained_source_budget())
      throw std::runtime_error("Prepared output images exceed the source budget");
    auto* hydrated = document.mutable_find<core::ImageIntent>(image.id);
    if (!hydrated) throw std::runtime_error("Image owner disappeared during output preparation");
    hydrated->original = std::move(prepared.intent.original);
    hydrated->video_source = std::move(prepared.intent.video_source);
    hydrated->recording_source = std::move(prepared.intent.recording_source);
    hydrated->audio_source = std::move(prepared.intent.audio_source);
    hydrated->audio_pending = prepared.intent.audio_pending;
    hydrated->audio_error = std::move(prepared.intent.audio_error);
    if (hydrated->video && prepared.intent.video) {
      hydrated->video->has_audio = prepared.intent.video->has_audio;
      if (!hydrated->video->editorial) hydrated->video->editorial = prepared.intent.video->editorial;
    }
    if (prepared.pixels && !image.video && !image.streamed) {
      const auto key = core::image_content_key(image);
      if (pixels.emplace(key, prepared.pixels).second) pixel_bytes += core::image_pixel_bytes(*prepared.pixels);
      if (pixel_bytes > 512ULL * 1024 * 1024)
        throw std::runtime_error("Pinned output images exceed the 512 MiB asset allowance");
    }
  }

  std::vector<core::ReferencePathEdit> requests;
  for (const auto& reference : core::external_references(document)) {
    // System-font requests deliberately use the production text bridge's installed
    // collection. File-bound fonts must match their saved identity exactly.
    if (reference.kind == core::ReferenceKind::font && reference.locator.empty()) continue;
    for (const auto& use : reference.uses) {
      if (!selected(use.owner) || document.raster.find_image(use.owner)) continue;
      requests.push_back(core::reference_path_edit(document, use));
    }
  }
  auto prepared = windows::prepare_references(document, requests, false, stop);
  cancelled(stop);
  if (!prepared.error.empty()) throw std::runtime_error(prepared.error);
  for (auto& [owner, source] : prepared.changes.alembic) {
    auto* group = document.mutable_find<core::GroupIntent>(owner);
    if (!group || !group->alembic) throw std::runtime_error("Alembic owner is unavailable");
    group->alembic->source = std::move(source.source);
  }
  std::unordered_set<const core::TextFontResource*> fonts;
  std::size_t font_bytes{};
  for (auto& [use, font] : prepared.changes.fonts) {
    auto* text = document.mutable_find<core::TextIntent>(use.owner);
    if (!text) throw std::runtime_error("Linked font owner is unavailable");
    const auto link = std::ranges::find_if(text->linked_fonts, [&](const auto& existing) {
      return existing.family == use.slot && existing.style == use.font_style;
    });
    if (link == text->linked_fonts.end() || *link != font || !font.resource)
      throw std::runtime_error("Linked font identity changed during output preparation");
    if (fonts.insert(font.resource.get()).second) font_bytes += font.resource->bytes.size();
    if (font_bytes > 128ULL * 1024 * 1024) throw std::runtime_error("Captured fonts exceed 128 MiB");
    link->resource = std::move(font.resource);
  }

  cancelled(stop);
  auto editor = std::make_unique<core::Editor>(std::move(document));
  // Files named by Data Source cells (data-sources.md 6.4). A command-line render reads files only.
  editor->data_sources.set_image_decoder([](const std::string& file, std::stop_token loading) {
    core::DataImageLoad load;
    if (file.find("://") != std::string::npos)
      load.message = "Image addresses are not downloaded by command-line rendering: " + file;
    else
      load.pixels = windows::ImageLinkJob::decode_still(core::reference_file_path(file), loading);
    return load;
  }, {});
  for (auto& [key, data] : pixels) {
    cancelled(stop);
    editor->images.publish_image(key, std::move(data));
  }
  for (const auto& [owner, audio] : prepared.changes.audio) {
    (void)owner;
    cancelled(stop);
    editor->fields.publish_sound_audio(core::sound_audio_key(audio.source), audio.data);
  }
  // The constructor and resource publications evaluate synchronously by default;
  // this accessor also waits/adopts if that policy ever changes.
  (void)editor->evaluation.evaluator();
  cancelled(stop);
  // This bootstrap has no renderer probe and uses the document's initial frame.
  // Its graph warnings cannot qualify the requested frame/configuration. The
  // production Final evaluator validates each captured sample with its adapters.
  return editor;
}

void complete_output_fonts(application::OutputSnapshot& snapshot, std::stop_token stop) {
  cancelled(stop);
  windows::ReferenceFontResources fonts(snapshot.fonts.begin(), snapshot.fonts.end());
  fonts = windows::complete_reference_fonts(snapshot.document, std::move(fonts), stop);
  cancelled(stop);
  decltype(snapshot.fonts) completed;
  completed.reserve(fonts.size());
  for (auto& [owner, resources] : fonts) completed.emplace(owner, std::move(resources));
  snapshot.fonts = std::move(completed);
}
} // namespace vecto::ui::desktop
