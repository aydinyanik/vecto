#pragma once
#include "vecto/core/references.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/text_font_resources.hpp"
#include "vecto/alembic/preview.hpp"
#include <QtGui/QImage>
#include <QtGui/QPainter>

namespace vecto::ui::windows {
struct ReferencePreviewInput {
  std::shared_ptr<const core::Document> document;
  core::ExternalReference reference;
  std::shared_ptr<const core::ImagePixels> pixels;
  std::shared_ptr<const core::SoundAudioData> audio;
  core::TextFontResources fonts;
};
struct ReferencePreviewData {
  core::ReferenceKind kind{};
  QImage poster;
  std::shared_ptr<core::VideoFrameReader> reader;
  std::shared_ptr<core::VideoFrameSource> video;
  std::shared_ptr<const core::SoundAudioData> audio;
  std::vector<core::SoundWaveformBucket> waveform;
  std::shared_ptr<const alembic::PreviewScene> scene;
  double duration{};
  QString audio_error;
};
// Worker-only; never publishes resources or changes accepted document identities.
ReferencePreviewData load_reference_preview(const ReferencePreviewInput&, bool thumbnail, std::stop_token);
QImage reference_preview_pixels(const core::ImagePixels&, int side);
QImage reference_preview_thumbnail(const ReferencePreviewInput&, int side, std::stop_token);
void paint_reference_scene(QPainter&, QRectF, const alembic::PreviewScene&, double yaw = -0.55, double pitch = 0.3, double zoom = 1, QPointF pan = {});
void paint_sound_waveform(QPainter&, QRectF, std::span<const core::SoundWaveformBucket>, QColor);
}
