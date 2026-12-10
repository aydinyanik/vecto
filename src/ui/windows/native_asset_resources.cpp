#include "native_asset_resources.hpp"
#include "reference_jobs.hpp"
#include "vecto/application/output.hpp"
#include "vecto/color/processor.hpp"
#include "vecto/core/editor.hpp"
#include "../../renderer/output_path_tracer.hpp"
#include "../../renderer/skia_output.hpp"
#include "../../renderer/skia_appearance_probe.hpp"
#include <QtCore/QBuffer>
#include <QtGui/QColorSpace>
#include <QtGui/QImage>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vecto::ui::windows {
namespace {
ImageLinkJob::Cache collect_document_resources(core::Document& document,
    const std::filesystem::path& directory, std::stop_token stop) {
  // Reopened bundles resolve accepted fonts before gathering fallback/animated
  // choices, so missing system installations cannot change their typography.
  std::vector<core::TextIntent> hydrated;
  for (const auto& text : document.texts()) {
    auto next = text; bool changed{};
    for (auto& link : next.linked_fonts) if (!link.resource) {
      core::ReferenceUse use; use.owner = text.id; use.slot = link.family; use.font_style = link.style;
      const auto loaded = reference_font(link.locator, use, link.relative_path, stop);
      if (loaded.digest != link.digest) throw std::runtime_error("Changed font resource: " + text.name);
      link.resource = loaded.resource; changed = true;
    }
    if (changed) hydrated.push_back(std::move(next));
  }
  for (auto& text : hydrated) {
    const auto id = text.id;
    if (!document.replace_text(id, std::move(text))) throw std::runtime_error("Cannot restore packaged font resources");
  }
  auto collected = collect_references(document, directory, {}, stop);
  if (collected.cancelled || stop.stop_requested()) throw std::runtime_error("Native asset preparation cancelled");
  if (!collected.error.empty()) throw std::runtime_error(collected.error);
  core::Editor prepared(document);
  const auto applied = prepared.references.apply_reference_changes(collected.changes, "Prepare Native Asset Resources");
  if (!applied.ok) throw std::runtime_error(applied.message);
  document = prepared.document_for_save();
  return std::move(collected.pixels);
}
}
ImageLinkJob::Cache collect_native_resources(application::NativeAsset& asset,
    const std::filesystem::path& directory, std::stop_token stop) {
  auto pixels = collect_document_resources(asset.document, directory, stop);
  asset.document.custom_properties.rewrite_preset_fallbacks([&](core::Document& fallback) {
    (void)collect_document_resources(fallback, directory, stop);
  });
  return pixels;
}

std::vector<std::uint8_t> prepare_native_preview(application::NativeAsset& asset,
    const std::filesystem::path& directory, std::stop_token stop) {
  const auto pixels = collect_native_resources(asset, directory, stop);
  auto bounds = asset.info.preview_bounds;
  if (!std::isfinite(bounds.width) || !std::isfinite(bounds.height) || bounds.width <= 0 || bounds.height <= 0)
    throw std::runtime_error("The selection has no finite preview bounds");
  const double scale = 512.0 / std::max(bounds.width, bounds.height);
  const auto width = static_cast<std::uint32_t>(std::max(1.0, std::ceil(bounds.width * scale)));
  const auto height = static_cast<std::uint32_t>(std::max(1.0, std::ceil(bounds.height * scale)));
  application::OutputSnapshot snapshot;
  snapshot.document = asset.document; snapshot.artboard = asset.document.artboard().id;
  snapshot.frame = asset.info.preview_frame; snapshot.images = pixels;
  snapshot.size = {width, height, static_cast<std::size_t>(width) * height * 16, scale};
  (void)snapshot.document.set_artboard_background(snapshot.artboard, core::Color{0, 0, 0, 0}, true);
  for (auto& [id, fonts] : complete_reference_fonts(asset.document, {}, stop)) snapshot.fonts.emplace(id, std::move(fonts));
  core::Document sampled;
  const auto scene = application::evaluate_output(snapshot, stop, renderer::make_appearance_renderer(), &sampled);
  renderer::OutputRenderer renderer;
  const core::Point origin{bounds.x, bounds.y};
  // 3D Layers are path-traced as in Final output; without the pass a 3D asset previews empty.
  renderer::OutputPathTracer tracer;
  const auto traced = tracer.trace(renderer, scene, sampled, snapshot.artboard, width, height, scale, origin, {}, stop);
  renderer::Layer3DDrawProvider layers;
  if (traced) layers = traced->provider();
  auto rendered = renderer.render(traced ? traced->scene : scene, width, height, scale, stop, origin,
      traced ? &layers : nullptr);
  color::Processor(color::Direction::working_to_srgb).apply(rendered.rgba, true);
  QImage image(static_cast<int>(width), static_cast<int>(height), QImage::Format_RGBA8888_Premultiplied);
  image.setColorSpace(QColorSpace::SRgb);
  for (std::uint32_t y = 0; y < height; ++y) {
    auto* row = image.scanLine(static_cast<int>(y));
    for (std::uint32_t x = 0; x < width; ++x)
      for (std::size_t channel = 0; channel < 4; ++channel)
        row[x * 4 + channel] = static_cast<unsigned char>(std::lround(std::clamp(rendered.rgba[y * width + x][channel], 0.F, 1.F) * 255.F));
  }
  QByteArray encoded; QBuffer buffer(&encoded); buffer.open(QIODevice::WriteOnly);
  if (stop.stop_requested() || !image.save(&buffer, "PNG")) throw std::runtime_error("Native asset preview cancelled or unavailable");
  return {reinterpret_cast<const std::uint8_t*>(encoded.constData()),
      reinterpret_cast<const std::uint8_t*>(encoded.constData()) + encoded.size()};
}
}  // namespace vecto::ui::windows
