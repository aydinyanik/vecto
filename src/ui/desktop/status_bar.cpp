#include "vecto/platform/environment.hpp"
#include "status_bar.hpp"

#include "tool_hints.hpp"
#include "../windows/motion_path_evidence_platform.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/attribute_help.hpp"
#include "../windows/timeline_playback_cache.hpp"
#include "../windows/ui_icons.hpp"
#include "../windows/visible_timer.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/gpu_memory_pressure.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtCore/QDateTime>
#include <QtCore/QFile>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/QFontMetrics>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#ifdef _MSC_VER
#include <share.h>
#endif
#ifndef _WIN32
#include <unistd.h>
#endif

namespace vecto_desktop {

namespace {
constexpr int kZoomWidth = 146;
constexpr int kMemoryWidth = 268;  // fits "RAM FULL" and "VRAM WAIT" together
constexpr int kInfoMessageMs = 6000;
constexpr int kWarningMessageMs = 12000;
// Bytes of RAM Vecto holds. Linux reads resident pages from statm: O(1), unlike
// smaps_rollup, whose page-table walk would stall the UI thread for a large heap.
double process_memory_bytes() {
#ifdef _WIN32
  return vecto::ui::windows::motion_path_private_bytes();
#else
  QFile file(QStringLiteral("/proc/self/statm"));
  if (!file.open(QIODevice::ReadOnly)) return -1.0;
  const auto fields = file.readAll().simplified().split(' ');
  bool ok = false;
  const auto pages = fields.size() > 1 ? fields[1].toDouble(&ok) : 0.0;
  return ok ? pages * double(sysconf(_SC_PAGESIZE)) : -1.0;
#endif
}
QString gigabytes(double bytes) {
  return QStringLiteral("%1 GB").arg(bytes / (1024.0 * 1024.0 * 1024.0), 0, 'f', 1);
}
}

StatusBar::StatusBar(DesktopShell& shell, QWidget* parent) : QWidget(parent), shell_(shell) {
  setObjectName(QStringLiteral("StatusBar"));
  setAttribute(Qt::WA_StyledBackground);
  hints_ = new StatusHints(this);
  message_timer_ = new QTimer(this);
  message_timer_->setSingleShot(true);
  connect(message_timer_, &QTimer::timeout, this, [this] { message_.clear(); show_current_message(); });
  zoom_controls_ = new QWidget(this);
  zoom_controls_->setObjectName(QStringLiteral("CanvasZoomControls"));
  auto* zoom_layout = new QHBoxLayout(zoom_controls_);
  zoom_layout->setContentsMargins(0, 0, 8, 0);
  zoom_layout->setSpacing(4);
  const auto zoom_button = [this, zoom_layout](QString name, QStringView icon, QString label) {
    auto* button = new QPushButton(zoom_controls_);
    button->setObjectName(name);
    button->setFixedSize(24, 18);
    vecto::ui::windows::set_icon_button(button, icon, label, {14, 14});
    button->setStyleSheet(QStringLiteral("QPushButton { background: transparent; border: none; padding: 0px; min-height: 0px; border-radius: 3px; } QPushButton:hover { background: #30312E; } QPushButton:focus { background: #343631; }"));
    zoom_layout->addWidget(button);
    return button;
  };
  memory_ = new QWidget(this);
  memory_->setObjectName(QStringLiteral("StatusMemory"));
  auto* memory_layout = new QHBoxLayout(memory_);
  memory_layout->setContentsMargins(0, 0, 8, 0);
  memory_layout->setSpacing(10);
  memory_layout->addStretch(1);
  const auto memory_label = [this, memory_layout](QString name, QString tooltip) {
    auto* label = new QLabel(memory_);
    label->setObjectName(name);
    // Canonical Dark colors, translated by the shared theme adapter like the zoom percent.
    label->setStyleSheet(QStringLiteral("QLabel { color: #C7C1B8; font-size: 11px; }"));
    label->setToolTip(tooltip);
    memory_layout->addWidget(label);
    return label;
  };
  evaluation_ = memory_label(QStringLiteral("StatusEvaluation"), {});
  vecto::ui::windows::bind_attribute_help(evaluation_,QStringLiteral("StatusEvaluation"));
  evaluation_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  // Fixed to the widest state so the timing never shifts the memory readout.
  QFont evaluation_font = evaluation_->font();
  evaluation_font.setPixelSize(11);
  evaluation_width_ = QFontMetrics(evaluation_font).horizontalAdvance(
      QStringLiteral("Preview-refining · eval 0000.000 ms")) + 4;
  evaluation_->setFixedWidth(evaluation_width_);
  memory_width_ = kMemoryWidth + evaluation_width_ + memory_layout->spacing();
  ram_ = memory_label(QStringLiteral("StatusRam"), QStringLiteral("RAM used by Vecto"));
  vram_ = memory_label(QStringLiteral("StatusVram"), {});
  vecto::ui::windows::bind_attribute_help(vram_, QStringLiteral("StatusVram"), {}, QStringLiteral("GPU memory free"));
  auto* memory_timer = new QTimer(this); memory_timer->setInterval(1000);
  connect(memory_timer, &QTimer::timeout, this, [this] { if (isVisible()) show_memory(); });
  memory_timer->start();
  auto* evaluation_timer = new QTimer(this); evaluation_timer->setInterval(250);
  connect(evaluation_timer, &QTimer::timeout, this, [this] { show_evaluation(); });
  vecto::ui::windows::run_while_visible(evaluation_timer, this);
  view_rotation_ = new QPushButton(zoom_controls_);
  view_rotation_->setObjectName(QStringLiteral("CanvasViewRotation"));
  view_rotation_->setFixedSize(64, 18);
  // Canonical Dark colors, translated by the shared theme adapter like the zoom percent.
  view_rotation_->setStyleSheet(QStringLiteral("QPushButton { color: #C7C1B8; background: transparent; border: none; padding: 0px; min-height: 0px; font-size: 11px; border-radius: 3px; } QPushButton:hover { background: #30312E; } QPushButton:focus { background: #343631; }"));
  vecto::ui::windows::bind_attribute_help(view_rotation_, QStringLiteral("CanvasViewRotation"));
  view_rotation_->hide();
  zoom_layout->addWidget(view_rotation_);
  auto* zoom_out = zoom_button(QStringLiteral("CanvasZoomOut"), u"zoom-out", QStringLiteral("Zoom out"));
  zoom_percent_ = new QPushButton(zoom_controls_);
  zoom_percent_->setObjectName(QStringLiteral("CanvasZoomPercent"));
  zoom_percent_->setFixedSize(54, 18);
  zoom_percent_->setStyleSheet(QStringLiteral("QPushButton { color: #C7C1B8; background: transparent; border: none; padding: 0px; min-height: 0px; font-size: 11px; border-radius: 3px; } QPushButton:hover { background: #30312E; } QPushButton:focus { background: #343631; }"));
  vecto::ui::windows::bind_attribute_help(zoom_percent_, QStringLiteral("CanvasZoomPercent"));
  zoom_layout->addWidget(zoom_percent_);
  auto* zoom_in = zoom_button(QStringLiteral("CanvasZoomIn"), u"zoom-in", QStringLiteral("Zoom in"));
  auto* zoom_fit = zoom_button(QStringLiteral("CanvasZoomFit"), u"maximize-2", QStringLiteral("Zoom to Fit Canvas"));
  auto& canvas = shell_.canvas();
  connect(zoom_out, &QPushButton::clicked, this, [&canvas] { canvas.set_zoom_scale(canvas.zoom_scale() / 1.1); });
  connect(zoom_in, &QPushButton::clicked, this, [&canvas] { canvas.set_zoom_scale(canvas.zoom_scale() * 1.1); });
  connect(zoom_fit, &QPushButton::clicked, this, [&canvas] { canvas.fit_canvas(); });
  connect(zoom_percent_, &QPushButton::clicked, this, [&canvas] { canvas.set_zoom_scale(canvas.zoom_readout_unit()); });
  connect(view_rotation_, &QPushButton::clicked, this, [&canvas] { canvas.reset_view_rotation(); });
  canvas.viewRotationChanged = [bar = QPointer<StatusBar>(this)](vecto::core::CanvasViewRotation rotation) {
    if (bar) bar->show_view_rotation(rotation);
  };
  canvas.zoomChanged = [bar = QPointer<StatusBar>(this)](double scale) {
    if (bar) bar->show_zoom(scale);
  };
  show_zoom(canvas.zoom_scale());
  show_memory();
}

void StatusBar::show_message(const QString& message, StatusTone tone) {
  message_ = message;
  message_tone_ = tone;
  if (message.isEmpty()) message_timer_->stop();
  else message_timer_->start(tone == StatusTone::info ? kInfoMessageMs : kWarningMessageMs);
  show_current_message();
}

QString StatusBar::message() const { return hints_->message(); }

void StatusBar::show_alert(const QString& message) {
  alert_ = message;
  message_.clear();  // a notice from before the alert never hides it
  message_timer_->stop();
  show_current_message();
}

void StatusBar::show_canvas_message(const QString& message) {
  // Like any notice: over a renderer alert until it fades, then the alert (still true) returns.
  show_message(message);
}

void StatusBar::show_current_message() {
  // A notice after the alert shows until it fades; the alert then returns.
  if (!alert_.isEmpty() && !message_.isEmpty()) hints_->set_message(message_, message_tone_);
  else if (!alert_.isEmpty()) hints_->set_message(alert_, StatusTone::error);
  else if (!evaluation_warning_.isEmpty()) hints_->set_message(evaluation_warning_, StatusTone::warning);
  else if (!message_.isEmpty()) hints_->set_message(message_, message_tone_);
  else hints_->set_message(tool_state_, StatusTone::info);
}

void StatusBar::show_evaluation() {
  const auto& editor = shell_.editor();
  const auto& metrics = editor.frame.metrics();
  const auto quality = editor.frame.quality();
  const QString quality_state = quality == vecto::core::EvaluationQuality::interactive
      ? QStringLiteral("Interactive") : quality == vecto::core::EvaluationQuality::preview
          ? QStringLiteral("Preview-refining") : QStringLiteral("Final");
  auto evaluation = QStringLiteral("%1 · eval %2 ms").arg(quality_state).arg(metrics.last_duration_ms, 0, 'f', 3);
  const auto session = editor.timeline.playback_session();
  const auto cache_ms = session ? session->timing.elapsed_ms() : -1.0;
  QString cache_time;
  if (session && !session->building && !session->rendering && !session->idle_suspended && cache_ms >= 0.0)
    cache_time = QStringLiteral(" · cache %1 s").arg(cache_ms / 1000.0, 0, 'f', 3);
  evaluation += cache_time;
  const auto gpu=shell_.canvas().metrics();
  if(gpu.particle_count_systems)
    evaluation+=QStringLiteral(" · GPU live %1%2").arg(gpu.particle_live_count)
        .arg(gpu.particle_count_pending?QStringLiteral(" …"):QString{});
  else if(gpu.particle_count_pending)evaluation+=QStringLiteral(" · GPU live …");
  if(gpu.particle_preview_fraction<1.)evaluation+=QStringLiteral(" · Particle preview %1%").arg(100*gpu.particle_preview_fraction,0,'f',0);
  if(gpu.particle_capacity_exhausted)evaluation+=QStringLiteral(" · Particle capacity reached");
  if(!gpu.particle_render_diagnostic.empty())evaluation+=QStringLiteral(" · ")+QString::fromStdString(gpu.particle_render_diagnostic);
  if (evaluation_->text() != evaluation) {
    evaluation_->setText(evaluation);
    const int label_width = std::max(evaluation_width_, evaluation_->fontMetrics().horizontalAdvance(evaluation) + 4);
    if (evaluation_->width() != label_width) {
      evaluation_->setFixedWidth(label_width);
      memory_width_ = kMemoryWidth + label_width + memory_->layout()->spacing();
      layout_contents();
    }
    evaluation_->setToolTip(vecto::ui::windows::attribute_help_text(evaluation_)+
        QStringLiteral("\nScene generation %1 · path cache misses %2 · deformer evaluations %3")
        .arg(metrics.scene_generation).arg(metrics.path_misses).arg(metrics.bend_evaluations));
  }
}

namespace {
// The first shown image whose frame holds NaN/Inf pixels that no NaN Cleanup repairs.
QString image_defect_warning(const vecto::core::EditorServices& editor) {
  for (const auto& defects : editor.evaluation.image_defects()) {
    if (defects.current == 0 || defects.repaired) continue;
    const auto name = editor.session.document().name_of(defects.owner);
    return QStringLiteral("%1: %2 NaN/Inf pixels on this frame · FX > Blur & Sharpen > NaN Cleanup repairs them")
        .arg(QString::fromUtf8(name.data(), qsizetype(name.size())))
        .arg(defects.current);
  }
  return {};
}
} // namespace

void StatusBar::sync() {
  auto& canvas = shell_.canvas();
  const auto& editor = shell_.editor();
  show_evaluation();
  auto hints = active_tool_hints(canvas);
  hints_->set_hints(hints.tool, std::move(hints.hints));
  tool_state_ = canvas.shape_builder_tool_active() ? canvas.shape_builder_status() : QString{};
  evaluation_warning_.clear();
  if (editor.evaluation.evaluation_warning()) {
    const auto& warning = *editor.evaluation.evaluation_warning();
    evaluation_warning_ = QString::fromStdString(warning.detail) +
        (warning.stale_cache ? QStringLiteral(" · showing stale last-valid cache") : QString{});
  }
  if (evaluation_warning_.isEmpty()) evaluation_warning_ = image_defect_warning(editor);
  show_current_message();
}

void StatusBar::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  layout_contents();
}

void StatusBar::layout_contents() {
  const int zoom = zoom_width();
  const int memory_left = std::max(0, width() - zoom - memory_width_);
  hints_->setGeometry(0, 0, memory_left, height());
  memory_->setGeometry(memory_left, 0, std::min(memory_width_, width() - memory_left), height());
  zoom_controls_->setGeometry(width() - zoom, 0, zoom, height());
}

void StatusBar::show_memory() {
  const auto ram = process_memory_bytes();
  // The playback cache stopped filling at its RAM budget: say so in red.
  const bool full = vecto::ui::windows::playback_cache_ram_full(shell_.editor());
  const auto amount = ram >= 0 ? gigabytes(ram) : QStringLiteral("—");
  const auto ram_text = full ? QStringLiteral("RAM FULL ") + amount : QStringLiteral("RAM ") + amount;
  if (ram_->text() != ram_text) {
    ram_->setText(ram_text);
    ram_->setStyleSheet(full ? QStringLiteral("QLabel { color: #FF6B6B; font-size: 11px; font-weight: 600; }")
                             : QStringLiteral("QLabel { color: #C7C1B8; font-size: 11px; }"));
    ram_->setToolTip(full ? QStringLiteral("The playback cache has used its whole RAM budget, so frames beyond the cached run "
        "are not cached. Switch the Cache mode to Full Frames, or trim the preview range to the cached frames.")
                          : QStringLiteral("RAM used by Vecto"));
  }
  const auto gpu = shell_.canvas().renderer_resources();
  // Waiting for GPU memory (core::GpuMemoryPressure): heavy GPU work is paused; say so in red.
  const bool waiting = vecto::core::GpuMemoryPressure::instance().status().waiting;
  const auto amount_text = gigabytes(double(gpu.local_video_budget > gpu.local_video_bytes
      ? gpu.local_video_budget - gpu.local_video_bytes : 0));
  const auto vram_text = !gpu.video_memory_available ? QStringLiteral("VRAM —")
      : waiting ? QStringLiteral("VRAM WAIT ") + amount_text : QStringLiteral("VRAM ") + amount_text + QStringLiteral(" free");
  if (vram_->text() != vram_text) {
    vram_->setText(vram_text);
    vram_->setStyleSheet(waiting ? QStringLiteral("QLabel { color: #FF6B6B; font-size: 11px; font-weight: 600; }")
                                 : QStringLiteral("QLabel { color: #C7C1B8; font-size: 11px; }"));
  }
  // Diagnostics: VECTO_GPU_MEMORY_LOG=<file> appends the canvas context's GPU memory every second.
  static const std::string memory_log =
      vecto::platform::environment_value("VECTO_GPU_MEMORY_LOG").value_or(std::string{});
  if (!memory_log.empty()) {
    const auto detail = shell_.canvas().renderer_resources(true);
#ifdef _MSC_VER
    // Shared like fopen, so the log stays readable while it is appended.
    FILE* file = _fsopen(memory_log.c_str(), "a", _SH_DENYNO);
#else
    FILE* file = std::fopen(memory_log.c_str(), "a");
#endif
    if (file) {
      constexpr double kMiB = 1024.0 * 1024.0;
      std::fprintf(file, "t=%lld ram=%.0f vram_used=%.0f skia_budgeted=%.0f limit=%.0f purgeable=%.0f "
                   "unbudgeted=%.0f MiB\n", static_cast<long long>(QDateTime::currentSecsSinceEpoch()),
                   ram / kMiB, detail.local_video_bytes / kMiB, detail.skia_cache_bytes / kMiB,
                   detail.skia_cache_limit / kMiB, detail.skia_purgeable_bytes / kMiB,
                   detail.app_texture_bytes / kMiB);
      std::fclose(file);
    }
  }
}

int StatusBar::zoom_width() const {
  // The readout and its layout spacing join the zoom controls only while shown.
  return kZoomWidth + (view_rotation_ && !view_rotation_->isHidden() ? view_rotation_->width() + 4 : 0);
}

void StatusBar::show_view_rotation(vecto::core::CanvasViewRotation rotation) {
  const bool shown = !rotation.identity();
  if (shown) {
    // Show the turn as -180..180 so a small counterclockwise turn reads as negative.
    double degrees = rotation.degrees > 180.0 ? rotation.degrees - 360.0 : rotation.degrees;
    const auto angle = QStringLiteral("%1°").arg(degrees, 0, 'f', std::abs(degrees - std::round(degrees)) < 0.05 ? 0 : 1);
    const auto text = rotation.flip ? QStringLiteral("Flip ") + angle : angle;
    if (view_rotation_->text() != text) view_rotation_->setText(text);
    view_rotation_->setAccessibleName(QStringLiteral("View rotated %1%2. Click to reset")
        .arg(angle, rotation.flip ? QStringLiteral(" and flipped") : QString{}));
  }
  if (view_rotation_->isHidden() != !shown) {
    view_rotation_->setVisible(shown);
    layout_contents();
  }
}

void StatusBar::show_zoom(double scale) {
  // On a Material artboard the percentage counts texture pixels (MAT-013).
  scale /= shell_.canvas().zoom_readout_unit();
  const QString value = QStringLiteral("%1%").arg(scale * 100.0, 0, 'f', scale < 0.1 ? 1 : 0);
  if (zoom_percent_->text() != value) zoom_percent_->setText(value);
  zoom_percent_->setAccessibleName(QStringLiteral("Canvas zoom %1. Click for 100 percent").arg(value));
}

}  // namespace vecto_desktop
