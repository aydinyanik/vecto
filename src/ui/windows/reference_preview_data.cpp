#include "reference_preview_data.hpp"
#include "reference_jobs.hpp"
#include "vecto/application/video_media.hpp"
#include "vecto/color/processor.hpp"
#include "vecto/core/sound_audio_preview.hpp"
#include "vecto/alembic/reader.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include <QtGui/QRawFont>
#include <QtGui/QPainterPath>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vecto::ui::windows {
namespace {
QImage font_sample(const ReferencePreviewInput& input, int side, std::stop_token stop) {
  const auto& use = input.reference.uses.front();
  QByteArray bytes;
  if (!input.reference.locator.empty()) {
    const auto font = reference_font(input.reference.locator, use, true, stop);
    if (font.digest != input.reference.digest) throw std::runtime_error("Font changed; reload the reference before previewing");
    bytes = QByteArray(reinterpret_cast<const char*>(font.resource->bytes.data()), qsizetype(font.resource->bytes.size()));
  } else {
    for (const auto& blob : input.fonts.blobs) {
      QByteArray candidate(reinterpret_cast<const char*>(blob->bytes.data()), qsizetype(blob->bytes.size()));
      QRawFont raw(candidate, 32);
      if (raw.familyName().toStdString() == use.slot) { bytes = std::move(candidate); if (raw.styleName().toStdString() == use.font_style) break; }
    }
  }
  QImage image(side, side * 3 / 4, QImage::Format_ARGB32_Premultiplied); image.fill(QColor("#191b20"));
  QPainter painter(&image); painter.setRenderHint(QPainter::Antialiasing); painter.setPen(QColor("#e8eaf0"));
  const bool tiny = side <= 128;
  const QString sample = tiny ? "Ag" : "Aa Bb Cc\nThe quick brown fox\n0123456789";
  const double size = tiny ? side * 0.5 : side * 0.055;
  if (!bytes.isEmpty()) {
    QRawFont font(bytes, size); if (!font.isValid()) throw std::runtime_error("Cannot preview this font");
    const auto lines = sample.split('\n'); double y = (image.height() - lines.size() * size * 1.6) / 2 + size;
    for (const auto& line : lines) {
      const auto glyphs = font.glyphIndexesForString(line); const auto advances = font.advancesForGlyphIndexes(glyphs);
      double width = 0; for (const auto& advance : advances) width += advance.x();
      double x = (side - width) / 2;
      painter.setBrush(painter.pen().color());
      for (qsizetype i = 0; i < glyphs.size(); ++i) { painter.drawPath(font.pathForGlyph(glyphs[i]).translated(x, y)); x += advances[i].x(); }
      y += size * 1.6;
    }
  } else {
    QFont font(QString::fromStdString(use.slot)); font.setStyleName(QString::fromStdString(use.font_style)); font.setPixelSize(int(size));
    painter.setFont(font); painter.drawText(image.rect(), Qt::AlignCenter, sample);
  }
  return image;
}
std::vector<core::SoundWaveformBucket> waveform(const core::SoundAudioData& data, std::stop_token stop) {
  if (!data.waveform.empty()) return data.waveform;
  std::vector<core::SoundWaveformBucket> result(1024);
  // Streamed editorial sources keep no full PCM; read the bounded peak pyramid instead.
  if (data.stream || !data.peaks.empty()) {
    for (std::size_t i = 0; i < result.size(); ++i)
      if (const auto peak = core::sound_peak_range(data, data.duration * i / result.size(), data.duration * (i + 1) / result.size()))
        result[i] = *peak;
    return result;
  }
  const auto frames = static_cast<std::uint64_t>(data.duration * data.sample_rate);
  for (std::size_t i = 0; i < result.size(); ++i) {
    if (stop.stop_requested()) throw std::runtime_error("Preview cancelled");
    const auto first = frames * i / result.size(), last = frames * (i + 1) / result.size();
    for (auto frame = first; frame < last; ++frame) for (float value : core::sound_pcm_at(data, double(frame) / data.sample_rate)) {
      result[i].minimum = std::min(result[i].minimum, value); result[i].maximum = std::max(result[i].maximum, value);
    }
  }
  return result;
}
}
QImage reference_preview_pixels(const core::ImagePixels& source, int side) {
  // Software frame readers supply CPU pixels directly: no GPU readback here.
  if (!source.width || !source.height || source.half_rgba.size() != std::size_t(source.width) * source.height) return {};
  side = std::clamp(side, 1, int(std::max(source.width, source.height)));
  const auto target = QSize(int(source.width), int(source.height)).scaled(side, side, Qt::KeepAspectRatio).expandedTo({1, 1});
  std::vector<color::Pixel> pixels(std::size_t(target.width()) * target.height());
  if (target.width() == int(source.width) && target.height() == int(source.height)) {
    std::ranges::transform(source.half_rgba, pixels.begin(), core::half_to_float_pixel);
  } else for (int y = 0; y < target.height(); ++y) for (int x = 0; x < target.width(); ++x) {
    // Fixed 4x4 box samples bound conversion work independently of source resolution.
    color::Pixel sum{};
    for (int sy = 0; sy < 4; ++sy) for (int sx = 0; sx < 4; ++sx) {
      const auto ix = std::min(source.width - 1, std::uint32_t((x + (sx + .5) / 4) * source.width / target.width()));
      const auto iy = std::min(source.height - 1, std::uint32_t((y + (sy + .5) / 4) * source.height / target.height()));
      const auto pixel = core::image_pixel(source, std::size_t(iy) * source.width + ix);
      for (int c = 0; c < 4; ++c) sum[c] += pixel[c] / 16;
    }
    pixels[std::size_t(y) * target.width() + x] = sum;
  }
  static thread_local const color::Processor to_srgb(color::Direction::working_to_srgb);
  to_srgb.apply(pixels, true);
  QImage image(target, QImage::Format_RGBA8888_Premultiplied);
  for (int y = 0; y < target.height(); ++y) for (int x = 0; x < target.width(); ++x) {
    auto* out = image.scanLine(y) + x * 4; const auto& p = pixels[std::size_t(y) * target.width() + x];
    const float alpha = std::clamp(p[3], 0.f, 1.f);
    for (int c = 0; c < 4; ++c) out[c] = static_cast<uchar>(std::lround(std::clamp(p[c], 0.f, c == 3 ? 1.f : alpha) * 255));
  }
  return image;
}
ReferencePreviewData load_reference_preview(const ReferencePreviewInput& input, bool thumbnail, std::stop_token stop) {
  ReferencePreviewData result; const auto& reference = input.reference; result.kind = reference.kind;
  if (reference.uses.empty()) throw std::runtime_error("Reference has no owner");
  const auto& owner = reference.uses.front().owner;
  if (reference.kind == core::ReferenceKind::font) { result.poster = font_sample(input, thumbnail ? 96 : 720, stop); return result; }
  if (reference.kind == core::ReferenceKind::alembic) {
#ifdef VECTO_ALEMBIC
    const auto path = core::reference_file_path(reference.locator);
    if (alembic::fingerprint(path) != reference.digest) throw std::runtime_error("Alembic changed; reload the reference before previewing");
    result.scene = alembic::read_preview(path, stop); return result;
#else
    throw std::runtime_error("Alembic preview is unavailable in this build");
#endif
  }
  if (const auto* original = input.document->raster.find_image(owner)) {
    auto image = *original;
    if (!image.video) {
      auto pixels = input.pixels;
#ifdef VECTO_LINKED_IMAGES
      if (!pixels) pixels = ImageLinkJob::prepare(image, false, stop).pixels;
#endif
      if (!pixels) throw std::runtime_error("Image preview unavailable");
      result.poster = reference_preview_pixels(*pixels, thumbnail ? 96 : 1024); return result;
    }
#ifdef VECTO_VIDEO_MEDIA
    if (reference_digest(*input.document, reference, stop) != reference.digest)
      throw std::runtime_error("Media changed; reload the reference before previewing");
    if (core::is_editorial_audio(image)) {
      if (!image.audio_source) {
        image = application::open_editorial_audio(image, stop);
        if (image.digest != original->digest) throw std::runtime_error("Audio changed; reload the reference before previewing");
      }
      result.audio = image.audio_source;
    } else {
      if (!image.video_source) {
        image = application::prepare_video_media(image, stop);
        if (image.digest != original->digest) throw std::runtime_error("Video changed; reload the reference before previewing");
      }
      result.video = image.video_source;
      result.reader = result.video->make_preview_reader(stop, thumbnail ? 96 : 720);
      const auto frame = result.reader ? result.reader->frame(0) : result.video->frame(0, true);
      if (frame) result.poster = reference_preview_pixels(*frame, thumbnail ? 96 : 720);
      result.duration = image.video->duration_seconds;
      if (!thumbnail && reference.kind == core::ReferenceKind::video) {
        // Reuse the existing bounded PCM decoder for the video's audio stream.
        try {
          auto audio_image = image; audio_image.video->editorial = core::EditorialMedia{}; audio_image.video->editorial->audio = true;
          audio_image.video->source_in = 0; audio_image.video->source_out = 0; audio_image.video->start_seconds = 0;
          audio_image = application::open_editorial_audio(audio_image, stop);
          if (audio_image.digest != original->digest) throw std::runtime_error("Video audio changed; reload the reference");
          result.audio = audio_image.audio_source;
        } catch (const std::exception& error) {
          const QString message = QString::fromUtf8(error.what());
          if (!message.startsWith("Find editorial audio stream")) result.audio_error = message;
        }
      }
    }
#else
    throw std::runtime_error("Media playback is unavailable in this build");
#endif
  } else if (const auto* sound = input.document->find_sound(owner)) {
    result.audio = input.audio;
    if (!result.audio) {
      auto prepared = core::prepare_sound_audio(sound->sound_audio.source, false, stop);
      if (!prepared.error.empty()) throw std::runtime_error(prepared.error);
      result.audio = prepared.data;
    }
  }
  if (reference.kind == core::ReferenceKind::audio) {
    if (!result.audio) throw std::runtime_error("Audio preview unavailable");
    result.duration = result.audio->duration; result.waveform = waveform(*result.audio, stop);
  }
  if (stop.stop_requested()) throw std::runtime_error("Preview cancelled");
  return result;
}
QImage reference_preview_thumbnail(const ReferencePreviewInput& input, int side, std::stop_token stop) {
  const auto data = load_reference_preview(input, true, stop);
  if (!data.poster.isNull()) return data.poster.scaled(side, side, Qt::KeepAspectRatio, Qt::SmoothTransformation);
  QImage image(side, side * 3 / 4, QImage::Format_ARGB32_Premultiplied); image.fill(QColor("#191b20")); QPainter painter(&image);
  if (data.scene) paint_reference_scene(painter, image.rect(), *data.scene);
  else if (data.audio) paint_sound_waveform(painter, image.rect().adjusted(3, 4, -3, -4), data.waveform, QColor("#8db6d8"));
  else return {};
  return image;
}
}
