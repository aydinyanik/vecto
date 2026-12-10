#include "output_runner.hpp"
#include "skia_output.hpp"
#include "output_path_tracer.hpp"
#include "skia_appearance_probe.hpp"
#include "vecto/application/output_encoding.hpp"
#include "vecto/application/output_video.hpp"
#include "vecto/application/output_sprite_sheet.hpp"
#include "vecto/application/svg_export.hpp"
#include "vecto/image_io/image_io.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>

namespace vecto::renderer {
namespace {
using application::OutputBatch;
using application::OutputSnapshot;

std::string path_text(const std::filesystem::path& path) {
  const auto text = path.u8string();
  return {reinterpret_cast<const char*>(text.data()), text.size()};
}
void validate_batch(const OutputBatch& job) {
  if (job.files.empty()) throw std::runtime_error("Output requires at least one target");
  application::OutputQueueBudget budget;
  budget.add(job);
  for (const auto& file : job.files) {
    const auto& snapshot = file.sequence_source ? *file.sequence_source : file.snapshot;
    if (core::video_output_format(snapshot.preset.format)) (void)application::output_frame_count(file.sequence_range);
  }
}

OutputPreviewPixels preview_pixels(const image_io::DecodedImage& verified) {
  const auto width = verified.metadata.width, height = verified.metadata.height;
  if (!width || !height || verified.pixels.size() != std::size_t(width) * height)
    throw std::runtime_error("Output verification did not provide a complete inspection image");
  const double ratio = std::min({1., 512. / width, 320. / height});
  OutputPreviewPixels result;
  result.width = std::max(1U, static_cast<std::uint32_t>(width * ratio));
  result.height = std::max(1U, static_cast<std::uint32_t>(height * ratio));
  result.rgba.resize(std::size_t(result.width) * result.height);
  for (std::uint32_t y = 0; y < result.height; ++y)
    for (std::uint32_t x = 0; x < result.width; ++x)
      result.rgba[std::size_t(y) * result.width + x] =
          verified.pixels[std::size_t(y / ratio) * width + std::size_t(x / ratio)];
  return result;
}

void account_sidecar_results(const OutputBatch& job, OutputRunResult& result) {
  for (const auto& sidecar : job.sidecars) {
    const auto& outcome = sidecar.result;
    const bool failed = outcome.state == "Failed", cancelled = outcome.state == "Cancelled";
    if (!failed && !cancelled) continue;
    // Media publication is irreversible. Keep its file states while recording
    // that the requested delivery as a whole did not finish successfully.
    if (failed) result.state = OutputRunState::failed;
    else if (result.state == OutputRunState::completed) result.state = OutputRunState::cancelled;
    if (!result.diagnostic.empty()) result.diagnostic += '\n';
    const auto path = outcome.destination.u8string();
    result.diagnostic += "OTIO sidecar " + std::string(path.begin(), path.end()) + ": " +
        (outcome.diagnostic.empty() ? outcome.state : outcome.diagnostic);
  }
}
}

OutputRunResult run_output_batch(OutputBatch& job, OutputRenderer& output, std::stop_token stop,
    const OutputRunOptions& options, const OutputRunCallbacks& callbacks) {
  const core::PlaybackForeground cache_paused;
  OutputRunResult result;
  OutputRunProgress current;
  current.total = static_cast<unsigned>(job.files.size());
  current.completed = job.processed();
  const auto notify = [&] { if (callbacks.progress) callbacks.progress(current); };
  const auto progress = [&](std::string_view state, std::string_view diagnostic = {},
      std::optional<core::Uuid> active_file = {}, std::string_view phase = {}) {
    if (job.tracked && callbacks.summary)
      callbacks.summary(job.summary(state, diagnostic, active_file, phase));
  };
  const auto report = [&](std::string_view state, std::string_view diagnostic = {}) {
    if (!job.tracked) return;
    job.report(state, diagnostic);
    progress(state, diagnostic);
  };
  const auto failure_report = [&](OutputRunState state, std::string_view diagnostic) {
    try { report(state == OutputRunState::cancelled ? "cancelled" : "failed", diagnostic); }
    catch (const std::exception& error) { result.report_errors.emplace_back(error.what()); }
  };
  const auto finish = [&] {
    if (job.tracked) result.summary = job.summary(result.state == OutputRunState::completed ? "Completed" :
        result.state == OutputRunState::cancelled ? "Cancelled" : "Failed", result.diagnostic);
  };
  try {
    validate_batch(job);
    if (!options.preview_only) job.preflight(stop);
    current.completed = job.processed();
    notify();
    report(job.processed() == job.files.size() && job.sidecars.empty() ? "completed" : "running");
  } catch (const std::exception& error) {
    current.completed = job.processed();
    notify();
    result.preflight_failed = true;
    result.diagnostic = error.what();
    result.state = stop.stop_requested() ? OutputRunState::cancelled : OutputRunState::failed;
    job.publish_sidecars(stop);
    account_sidecar_results(job, result);
    failure_report(result.state, result.diagnostic);
    finish();
    return result;
  }

  OutputPathTracer tracer;
  application::OutputEvaluation evaluation; // shared by the frames of one capture
  bool failed{};
  for (auto& file : job.files) {
    if (file.published || file.skipped) continue;
    const auto& destination = file.output_path();
    file.failure.clear();
    file.cancelled = false;
    try {
      if (stop.stop_requested()) throw std::runtime_error("Batch cancelled");
      current.rows_complete = 0;
      current.rows_total = file.snapshot.size.height;
      current.phase = OutputPhase::evaluating;
      notify();
      progress("Running", {}, file.snapshot.artboard, "Evaluating");
      auto snapshot = file.sequence_source ? *file.sequence_source : file.snapshot;
      snapshot.frame = file.snapshot.frame;
      core::Document sampled;
      const auto cached_frame = [&](const OutputSnapshot& captured, std::int64_t frame) {
        // Cached frames are F16; 32-bit Compositing Precision renders every frame.
        const bool full = captured.document.color.compositing_precision() == core::CompositingPrecision::full;
        // Cached frames show Main; a channel render draws its channel (procedural-materials.md 11).
        return callbacks.cached_frame && !full && captured.channel.empty() ? callbacks.cached_frame(captured, frame) :
            std::shared_ptr<const core::PlaybackPixels>{};
      };
      const auto reused = cached_frame(snapshot, snapshot.frame);
      const void* capture = file.sequence_source ? static_cast<const void*>(file.sequence_source.get()) :
          static_cast<const void*>(&file);
      auto scene = reused ? core::EvaluatedScene{} : application::evaluate_output(snapshot, stop,
          make_appearance_renderer(), &sampled, core::EvaluationQuality::final, &evaluation, capture);
      auto matte = reused ? core::artboard_background(*snapshot.document.find_artboard(snapshot.artboard)) :
          scene.artboards.front().color;
      if (core::video_output_format(snapshot.preset.format)) matte = application::video_matte(matte, snapshot.transparency_background);
      const core::Point output_origin{scene.artboard_bounds.x, scene.artboard_bounds.y};
      std::optional<TracedOutput> traced;
      const auto trace_frame = [&] {
        current.phase = OutputPhase::tracing;
        current.traced_samples = 0;
        current.traced_target = 0;
        notify();
        traced = tracer.trace(output, scene, sampled, snapshot.artboard, snapshot.size.width, snapshot.size.height,
            snapshot.size.scale, {scene.artboard_bounds.x, scene.artboard_bounds.y},
            {options.preview_only ? std::optional<unsigned>(64) : std::nullopt, [&](unsigned n, unsigned target) {
              current.traced_samples = n; current.traced_target = target; notify(); }}, stop);
      };
      const auto frame_scene = [&]() -> const core::EvaluatedScene& { return traced ? traced->scene : scene; };
      Layer3DDrawProvider layer_provider;
      const auto overlay = [&]() -> const Layer3DDrawProvider* {
        if (!traced) return nullptr;
        layer_provider = traced->provider();
        return &layer_provider;
      };
      const bool pdf = snapshot.preset.format == core::OutputFormat::pdf;
      if (snapshot.preset.format != core::OutputFormat::svg && !pdf && !reused) {
        progress("Running", {}, file.snapshot.artboard, "Path tracing 3D");
        trace_frame();
      }
      current.phase = OutputPhase::rendering;
      notify();
      progress("Running", {}, file.snapshot.artboard, "Rendering / encoding");
      OutputPixels pixels;
      application::EncodedOutput encoded;
      std::optional<application::SvgExportResult> svg;
      std::optional<application::PdfJobResult> pdf_result;
      std::unique_ptr<application::OutputPublication> publication;
      std::optional<std::string> sprite_json;  // A sprite sheet's frame data, published beside it.
      if (options.preview_only) {
        pixels = output.render(frame_scene(), snapshot.size.width, snapshot.size.height, snapshot.size.scale,
            stop, output_origin, overlay());
        current.phase = OutputPhase::encoding;
        notify();
        auto preview_preset = snapshot.preset;
        // Video previews flatten over the video matte, as the encoded frames do.
        const bool video = core::video_output_format(preview_preset.format);
        if (preview_preset.format == core::OutputFormat::svg || pdf || video)
          preview_preset.format = video ? core::OutputFormat::jpeg : core::OutputFormat::png;
        // A Data channel holds numbers: the preview shows them as encoded values, as its file does.
        if (snapshot.channel_data) {
          preview_preset.format = core::OutputFormat::png;
          for (auto& pixel : pixels.rgba)
            for (int c = 0; c < 3; ++c)
              pixel[c] = pixel[c] <= 0.04045F ? pixel[c] / 12.92F : std::pow((pixel[c] + 0.055F) / 1.055F, 2.4F);
        }
        encoded = application::encode_output(pixels.width, pixels.height, std::move(pixels.rgba), preview_preset,
            video ? matte : scene.artboards.front().color, stop, application::output_color_profile(snapshot));
      } else if (snapshot.preset.format == core::OutputFormat::svg) {
        const auto started = std::chrono::steady_clock::now();
        svg = application::encode_svg(scene, {snapshot.size.scale * snapshot.preset.svg_raster_scale,
            snapshot.size.width, snapshot.size.height, static_cast<int>(snapshot.preset.png_compression_level),
            snapshot.size.scale * core::document_pixels_per_inch,
            application::svg_swatch_variables(snapshot.document, static_cast<double>(snapshot.frame))},
            [&](const core::EvaluatedScene& isolated, core::Rect region, double scale, std::stop_token token) {
              const auto width = std::ceil(region.width * scale), height = std::ceil(region.height * scale);
              if (width < 1 || height < 1 || width * height > 16. * 1024 * 1024)
                throw std::runtime_error("SVG raster scope exceeds the 16 Mi-pixel limit; reduce Raster scale");
              auto crop = output.render(isolated, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height),
                  scale, token, {region.x, region.y});
              return image_io::encode_png(crop.width, crop.height, crop.rgba,
                  {static_cast<int>(snapshot.preset.png_compression_level)}, {}, token);
            }, [&](const core::DrawItem& item, const core::EvaluatedAppearanceEntry& entry,
                   core::Rect region, double scale, std::stop_token token) {
              const auto fill = output.render_fill(item, entry, region, scale, token);
              return image_io::encode_png(fill.width, fill.height, fill.rgba,
                  {static_cast<int>(snapshot.preset.png_compression_level)}, {}, token);
            }, stop);
        encoded.encode_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        encoded.file_bytes = svg->bytes.size();
      } else if (pdf) {
        auto pages = snapshot.preset.pdf.pages == core::PdfPageLayout::combined ?
            application::combined_pdf_pages(job, file) : std::vector<application::OutputBatchFile*>{&file};
        const auto started = std::chrono::steady_clock::now();
        pdf_result = application::export_pdf(output, pages, destination, stop, [&](std::size_t page) {
          current.rows_complete = static_cast<unsigned>(page);
          current.rows_total = static_cast<unsigned>(pages.size());
          notify();
        });
        // export_pdf has already committed. A later preview/report failure cannot
        // make that publication disappear from the retained job or audit summary.
        file.published = true;
        result.file_published = true;
        for (auto* page : pages) if (page != &file) { page->resolved_destination = destination; page->published = true; }
        encoded.encode_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        encoded.file_bytes = pdf_result->bytes;
      } else if (core::video_output_format(snapshot.preset.format)) {
        const auto frames = application::output_frame_count(file.sequence_range);
        current.rows_total = snapshot.size.height * frames;
        notify();
        const auto fps = snapshot.document.find_artboard(snapshot.artboard)->timeline.fps / file.sequence_range.step;
        publication = std::make_unique<application::OutputPublication>(destination, 16ULL * 1024 * 1024, file.overwrite);
        const application::OutputVideoAudio audio{
            file.audio ? core::compile_editorial_audio(file.snapshot.document, file.snapshot.artboard, stop)
                       : std::shared_ptr<const core::EditorialAudioMix>{},
            double(file.sequence_range.start) / file.snapshot.document.find_artboard(file.snapshot.artboard)->timeline.fps};
        encoded = application::encode_video_file(publication->file(), snapshot.size.width, snapshot.size.height,
            fps, frames, snapshot.preset,
            [&](unsigned index, const application::OutputVideoRowConsumer& consume) {
              const auto at = std::int64_t(file.sequence_range.start) + std::int64_t(index) * file.sequence_range.step;
              const auto cached = index ? cached_frame(file.snapshot, at) : reused;
              if (index && !cached) {
                snapshot = file.snapshot;
                snapshot.frame = at;
                current.phase = OutputPhase::evaluating;
                notify();
                scene = application::evaluate_output(snapshot, stop, make_appearance_renderer(), &sampled,
                    core::EvaluationQuality::final, &evaluation, capture);
                trace_frame();
              }
              current.phase = OutputPhase::rendering;
              notify();
              const auto rows = [&](std::uint32_t y, std::span<const application::OutputVideoPixel> strip) {
                consume(y, strip);
                current.rows_complete = index * snapshot.size.height + y +
                    static_cast<unsigned>(strip.size() / snapshot.size.width);
                notify();
              };
              pixels = cached ? output.render_video_rows(*cached, matte, rows, stop) :
                  output.render_video_rows(frame_scene(), snapshot.size.width, snapshot.size.height,
                      snapshot.size.scale, matte, rows, stop,
                      {scene.artboard_bounds.x, scene.artboard_bounds.y}, overlay());
            }, stop, [&] {
              current.phase = OutputPhase::verifying;
              notify();
              progress("Running", {}, file.snapshot.artboard, "Verifying video");
            }, audio);
      } else if (file.sprite_sheet) {
        // OUTPUT-006: every frame of the range rendered into its cell of one sheet.
        const auto frames = application::output_frame_count(file.sequence_range);
        const auto layout = application::sprite_sheet_layout(frames, snapshot.size.width, snapshot.size.height,
                                                             snapshot.preset);
        current.rows_total = std::uint64_t(snapshot.size.height) * frames;
        notify();
        std::vector<color::Pixel> sheet(std::size_t(layout.width) * layout.height);
        for (unsigned index = 0; index < frames; ++index) {
          const auto at = std::int64_t(file.sequence_range.start) + std::int64_t(index) * file.sequence_range.step;
          const auto cached = index ? cached_frame(file.snapshot, at) : reused;
          if (index && !cached) {
            snapshot = file.snapshot;
            snapshot.frame = at;
            current.phase = OutputPhase::evaluating;
            notify();
            scene = application::evaluate_output(snapshot, stop, make_appearance_renderer(), &sampled,
                core::EvaluationQuality::final, &evaluation, capture);
            trace_frame();
          }
          current.phase = OutputPhase::rendering;
          notify();
          const auto x = layout.cell_x(index), top = layout.cell_y(index);
          const auto rows = [&](std::uint32_t y, std::span<const color::Pixel> strip) {
            const auto count = static_cast<std::uint32_t>(strip.size() / snapshot.size.width);
            for (std::uint32_t row = 0; row < count; ++row) {
              const auto* source = strip.data() + std::size_t(row) * snapshot.size.width;
              std::copy(source, source + snapshot.size.width,
                        sheet.begin() + std::ptrdiff_t((std::size_t(top) + y + row) * layout.width + x));
            }
            current.rows_complete = index * snapshot.size.height + y + count;
            notify();
          };
          pixels = cached ? output.render_rows(*cached, rows, stop) :
              output.render_rows(frame_scene(), snapshot.size.width, snapshot.size.height, snapshot.size.scale,
                                 rows, stop, {scene.artboard_bounds.x, scene.artboard_bounds.y}, overlay());
        }
        const auto disk_estimate = std::uint64_t(layout.width) * layout.height * 16 + 16ULL * 1024 * 1024;
        publication = std::make_unique<application::OutputPublication>(destination, disk_estimate, file.overwrite);
        encoded = application::encode_output_file(publication->file(), layout.width, layout.height,
            snapshot.preset, matte, [&](const image_io::OutputRowConsumer& consume) {
              constexpr std::uint32_t strip_rows = 64;
              for (std::uint32_t y = 0; y < layout.height; y += strip_rows) {
                const auto count = std::min(strip_rows, layout.height - y);
                consume(y, std::span<const color::Pixel>(sheet.data() + std::size_t(y) * layout.width,
                                                         std::size_t(count) * layout.width));
              }
            }, stop, [&] {
              current.phase = OutputPhase::verifying;
              notify();
              progress("Running", {}, file.snapshot.artboard, "Verifying sprite sheet");
            }, snapshot.size.scale * core::document_pixels_per_inch, application::output_color_profile(snapshot),
            {}, snapshot.channel_data);
        const auto* board = file.snapshot.document.find_artboard(file.snapshot.artboard);
        sprite_json = application::sprite_sheet_json(layout, {
            path_text(destination.filename()), path_text(destination.stem()),
            board ? board->timeline.fps : 24.0, file.sequence_range,
            board ? application::sprite_sheet_tags(*board, file.sequence_range)
                  : std::vector<application::SpriteSheetTag>{}});
      } else {
        const auto disk_estimate = std::uint64_t(snapshot.size.width) * snapshot.size.height * 16 + 16ULL * 1024 * 1024;
        publication = std::make_unique<application::OutputPublication>(destination, disk_estimate, file.overwrite);
        encoded = application::encode_output_file(publication->file(), snapshot.size.width, snapshot.size.height,
            snapshot.preset, matte, [&](const image_io::OutputRowConsumer& consume) {
              const auto rows = [&](std::uint32_t y, std::span<const color::Pixel> strip) {
                consume(y, strip);
                current.rows_complete = y + static_cast<std::uint32_t>(strip.size() / snapshot.size.width);
                notify();
              };
              pixels = reused ? output.render_rows(*reused, rows, stop) :
                  output.render_rows(frame_scene(), snapshot.size.width, snapshot.size.height,
                      snapshot.size.scale, rows, stop, output_origin, overlay());
            }, stop, [&] {
              current.phase = OutputPhase::verifying;
              notify();
              progress("Running", {}, file.snapshot.artboard, "Verifying");
            }, snapshot.size.scale * core::document_pixels_per_inch, application::output_color_profile(snapshot),
            traced ? "Vecto path tracer: " + traced->summary : std::string{}, snapshot.channel_data);
      }
      // Vector delivery has no decoded raster inspection image. Its optional preview
      // remains a bounded scene preview, never advertised as verification of the file.
      if (options.collect_preview && !options.preview_only && (svg || pdf_result)) {
        const auto ratio = std::min({1., 512. / snapshot.size.width, 320. / snapshot.size.height});
        pixels = output.render(scene, std::max(1U, static_cast<std::uint32_t>(snapshot.size.width * ratio)),
            std::max(1U, static_cast<std::uint32_t>(snapshot.size.height * ratio)), snapshot.size.scale * ratio,
            stop, output_origin);
        encoded.verified.metadata.width = pixels.width;
        encoded.verified.metadata.height = pixels.height;
        encoded.verified.pixels = std::move(pixels.rgba);
      }
      if (options.collect_preview) result.preview = preview_pixels(encoded.verified);
      if (options.preview_only) {
        if (stop.stop_requested()) throw std::runtime_error("Draft preview cancelled");
      } else {
        current.phase = OutputPhase::publishing;
        notify();
        progress("Running", {}, file.snapshot.artboard, "Publishing");
        if (svg) application::publish_output(destination, svg->bytes, stop, file.overwrite);
        else if (publication) publication->commit(stop);
        if (sprite_json) {
          auto frames = destination;
          frames.replace_extension(".json");
          application::publish_output(frames, std::span(reinterpret_cast<const std::uint8_t*>(sprite_json->data()),
                                                        sprite_json->size()), stop, file.overwrite);
        }
        file.published = true;
        result.file_published = true; // Retain this fact even if a later audit report fails.
      }
      OutputFrameResult frame;
      frame.format = snapshot.preset.format;
      frame.source_revision = snapshot.source_revision;
      frame.frame = snapshot.frame;
      frame.size = snapshot.size;
      frame.destination = destination;
      frame.render_ms = pixels.render_ms;
      frame.readback_ms = pixels.readback_ms;
      frame.encode_ms = encoded.encode_ms;
      frame.verify_ms = encoded.verify_ms;
      if (svg) frame.svg = OutputFrameResult::SvgStats{
          svg->vector_paths, svg->embedded_images, svg->rasterized_fills, svg->rasterized_scopes};
      frame.pdf = std::move(pdf_result);
      if (traced) frame.trace_summary = traced->summary;
      frame.svg_3d_cards = svg && OutputPathTracer::traces(sampled);
      result.last_frame = std::move(frame);
      current.rows_complete = 0;
      current.completed = options.preview_only ? 1 : job.processed();
      notify();
      report(job.processed() == job.files.size() && job.sidecars.empty() ? "completed" : "running");
    } catch (const std::exception& error) {
      failed = true;
      file.failure = error.what();
      file.cancelled = stop.stop_requested();
      result.preview.reset();
      result.last_frame.reset();
      result.diagnostic = error.what();
      result.failed_destination = destination;
      failure_report(stop.stop_requested() ? OutputRunState::cancelled : OutputRunState::failed, error.what());
      break;
    }
  }
  result.state = !failed && (options.preview_only || job.processed() == job.files.size()) ? OutputRunState::completed :
      stop.stop_requested() ? OutputRunState::cancelled : OutputRunState::failed;
  if (!options.preview_only && !job.sidecars.empty()) {
    job.publish_sidecars(stop);
    account_sidecar_results(job, result);
    try { report(result.state == OutputRunState::completed ? "completed" :
        result.state == OutputRunState::cancelled ? "cancelled" : "failed", result.diagnostic); }
    catch (const std::exception& error) { result.report_errors.emplace_back(error.what()); }
  }
  finish();
  return result;
}
} // namespace vecto::renderer
