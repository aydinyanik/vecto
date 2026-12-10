#include "edge_smoothing_effect_controls.hpp"
#include "canvas_image_region.hpp"
#include "collapsible_attribute_section.hpp"
#include "mixed_value_widgets.hpp"
#include "ui_icons.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/image_intent.hpp"
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
constexpr int kSampleSize = 64;  // image pixels: enough boundaries for softened, non-integer upscales
// Outlines the measured square in black and white so it reads on any artwork.
QCursor sample_square_cursor(int size, qreal ratio) {
  QPixmap pixmap(QSize(size, size) * ratio);
  pixmap.setDevicePixelRatio(ratio); pixmap.fill(Qt::transparent);
  QPainter painter(&pixmap);
  painter.setPen(QPen(Qt::black, 1)); painter.drawRect(QRectF(.5, .5, size - 1, size - 1));
  painter.setPen(QPen(Qt::white, 1)); painter.drawRect(QRectF(1.5, 1.5, size - 3, size - 3));
  painter.end();
  return QCursor(pixmap, size / 2, size / 2);
}
// On-screen square for the sampled image area, kept usable at extreme zoom levels.
int cursor_size(double view_size) { return std::clamp(int(std::lround(view_size)), 12, 256); }
}  // namespace
EdgeSmoothingEffectControls::EdgeSmoothingEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("EdgeSmoothingEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0,0,0,0); layout->setSpacing(5); layout->setAlignment(Qt::AlignTop);
  auto* row = new QWidget(this); auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0,0,0,0); row_layout->setSpacing(5);
  auto* mode = new QComboBox(row); mode->setObjectName("edge_smoothing.mode");
  mode->setAccessibleName("Edge Smoothing Mode"); mode->setPlaceholderText(QString(QChar(0x2014)));
  for (const auto text : core::edge_smoothing_mode_labels)
    mode->addItem(QString::fromUtf8(text.data(), qsizetype(text.size())));
  bindings_.leading(editor_, mode, {.animatable = true,
      .addresses = [this] { return addresses("edge_smoothing.mode"); }, .property = "edge_smoothing.mode"},
      [this] { refresh(); changed_(); }, failed_, this);
  updates_.push_back([mode](const Entries& entries) {
    const auto first = entries.front().settings.mode;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.mode != first; });
    const QSignalBlocker blocker(mode); mode->setProperty("vectoMixed", mixed);
    mode->setCurrentIndex(mixed ? -1 : int(first));
  });
  const auto edit_mode = [this](core::EdgeSmoothingMode value) {
    core::EdgeSmoothingPatch patch; patch.mode = value; apply(patch, true);
  };
  connect(mode, qOverload<int>(&QComboBox::currentIndexChanged), this,
      [edit_mode](int value) { if (value >= 0) edit_mode(static_cast<core::EdgeSmoothingMode>(value)); });
  bind_property_default(mode, core::EdgeSmoothingSettings{}.mode, edit_mode);
  auto* caption = new QLabel("Mode", row); caption->setBuddy(mode);
  row_layout->addWidget(caption); row_layout->addWidget(mode, 1); layout->addWidget(row);
  // Algorithm tuning folds below the everyday rows; it shows while any of its rows applies.
  constexpr std::array<std::string_view, 6> tuning{"edge_smoothing.gamma", "edge_smoothing.temporal_stability",
      "edge_smoothing.diffusion_time", "edge_smoothing.noise_scale", "edge_smoothing.integration_scale",
      "edge_smoothing.coherence"};
  QVBoxLayout* advanced_rows{};
  auto* advanced = new CollapsibleAttributeSection(QStringLiteral("Advanced"), [&](QWidget* parent) {
    auto* body = new QWidget(parent); advanced_rows = new QVBoxLayout(body);
    advanced_rows->setContentsMargins(0,0,0,0); advanced_rows->setSpacing(5); return body;
  }, this);
  advanced->setDefaultExpanded(false);
  for (const auto spec : core::kEdgeSmoothingParameters) {
    const auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
    const std::string id(spec.property);
    auto* wrapper = ui::make_numeric_field(label, core::EdgeSmoothingSettings{}.*spec.member * spec.display_scale,
        {.accessible_name = QStringLiteral("Edge Smoothing ") + label,
         .minimum = spec.minimum * spec.display_scale, .maximum = spec.maximum * spec.display_scale,
         .decimals = 2, .step = 1, .suffix = QString::fromUtf8(spec.suffix.data(), qsizetype(spec.suffix.size()))}, this);
    auto* field = wrapper->editor(); field->setObjectName(QString::fromStdString(id));
    field->setToolTip(QString::fromUtf8(spec.tooltip.data(), qsizetype(spec.tooltip.size())));
    bindings_.leading(editor_, field, {.animatable = true, .addresses = [this,id] { return addresses(id); }, .property = id},
        [this] { refresh(); changed_(); }, failed_, this);
    updates_.push_back([wrapper,field,spec](const Entries& entries) {
      wrapper->setVisible(std::ranges::all_of(entries, [&](const auto& t) {
        return core::edge_smoothing_parameter_applies(t.settings, spec.property);
      }));
      const double first = entries.front().settings.*spec.member;
      set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
          first * spec.display_scale);
    });
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this,spec](double value) {
      core::EdgeSmoothingPatch patch; patch.*spec.patch = value / spec.display_scale; apply(patch, false);
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
    if (std::ranges::find(tuning, spec.property) != tuning.end()) { advanced_rows->addWidget(wrapper); continue; }
    if (spec.property != "edge_smoothing.pixel_size") { layout->addWidget(wrapper); continue; }
    auto* pixel_row = new QWidget(this); auto* pixel_layout = new QHBoxLayout(pixel_row);
    pixel_layout->setContentsMargins(0,0,0,0); pixel_layout->setSpacing(5);
    sample_ = new QPushButton(pixel_row); sample_->setObjectName("edge_smoothing.pixel_size.sample");
    sample_->setCheckable(true); sample_->setFixedSize(28, 28);
    sample_->setAccessibleName(QStringLiteral("Sample Edge Smoothing Pixel Size"));
    set_icon_button(sample_, u"pipette", QStringLiteral(
        "Sample Pixel Size: click an area of enlarged, stair-stepped pixels on a linked image; Escape cancels"), {17, 17});
    connect(sample_, &QPushButton::clicked, this, [this](bool checked) { set_sampling(checked); });
    pixel_layout->addWidget(wrapper, 1); pixel_layout->addWidget(sample_); layout->addWidget(pixel_row);
    updates_.push_back([this,pixel_row](const Entries& entries) {
      const bool visible = std::ranges::all_of(entries, [](const auto& t) {
        return core::edge_smoothing_parameter_applies(t.settings, "edge_smoothing.pixel_size");
      });
      pixel_row->setVisible(visible);
      if (!visible) set_sampling(false);
    });
  }
  layout->addWidget(advanced);
  updates_.push_back([advanced, tuning](const Entries& entries) {
    advanced->setVisible(std::ranges::any_of(tuning, [&](std::string_view id) {
      return std::ranges::all_of(entries, [&](const auto& t) { return core::edge_smoothing_parameter_applies(t.settings, id); });
    }));
  });
  hide();
}
EdgeSmoothingEffectControls::~EdgeSmoothingEffectControls() {
  destroying_ = true; set_sampling(false);
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool EdgeSmoothingEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void EdgeSmoothingEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_.stale()) gesture_.release();
  if (gestureActive()) return;
  active_ = effect && effect->type == core::EffectType::edge_smoothing;
  if (!active_) set_sampling(false);
  setVisible(active_); if (active_) refresh();
}
void EdgeSmoothingEffectControls::set_sampling(bool enabled) {
  if (sampling_ == enabled) return;
  sampling_ = enabled;
  if (sample_) sample_->setChecked(enabled);
  if (enabled) {
    qApp->installEventFilter(this);
    cursor_size_ = kSampleSize;
    QApplication::setOverrideCursor(sample_square_cursor(cursor_size_, devicePixelRatioF()));
  } else {
    qApp->removeEventFilter(this);
    QApplication::restoreOverrideCursor();
  }
}
bool EdgeSmoothingEffectControls::eventFilter(QObject* watched, QEvent* event) {
  if (!sampling_) return QWidget::eventFilter(watched, event);
  if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
    set_sampling(false); return true;
  }
  if (event->type() == QEvent::MouseMove) {
    // The square shows the image area that a click measures at the current zoom.
    const auto global = static_cast<QMouseEvent*>(event)->globalPosition().toPoint();
    if (const auto region = canvas_image_at(this, global, kSampleSize); region && region->view_size > 0)
      if (const int size = cursor_size(region->view_size); size != cursor_size_) {
        cursor_size_ = size;
        QApplication::changeOverrideCursor(sample_square_cursor(size, devicePixelRatioF()));
      }
    return false;
  }
  if (event->type() != QEvent::MouseButtonPress) return false;
  const auto* mouse = static_cast<QMouseEvent*>(event);
  const QPoint global = mouse->globalPosition().toPoint();
  // The button's own click toggles sampling off.
  if (sample_ && sample_->rect().contains(sample_->mapFromGlobal(global))) return false;
  set_sampling(false);
  if (mouse->button() != Qt::LeftButton) return false;
  // Ask the canvas first: native composition hosts can hide it from widgetAt.
  if (canvas_image_at(this, global, kSampleSize)) { sample_pixel_size(global); return true; }
  for (auto* hit = QApplication::widgetAt(global); hit; hit = hit->parentWidget())
    if (hit->objectName() == QStringLiteral("skiaCanvas")) {
      failed_(QStringLiteral("Pixel Size sampling needs a linked image under the square."));
      return true;
    }
  return false;
}
void EdgeSmoothingEffectControls::sample_pixel_size(QPoint global) {
  const auto region = canvas_image_at(this, global, kSampleSize);
  auto pixels = region ? region->pixels : nullptr;
  // GPU-only images are read back once, for this click only.
  if (pixels && pixels->half_rgba.empty() && pixels->external) pixels = pixels->external->cpu_pixels();
  const auto size = pixels ? core::estimate_pixel_size(*pixels, region->x, region->y, region->width, region->height)
                           : std::nullopt;
  if (!size) {
    failed_(QStringLiteral("No clear pixel block size under the square. Sample an area with several "
                           "stair-stepped edges between flat colors."));
    return;
  }
  const auto& spec = *std::ranges::find(core::kEdgeSmoothingParameters, "edge_smoothing.pixel_size",
                                      &core::EdgeSmoothingParameter::property);
  core::EdgeSmoothingPatch patch; patch.pixel_size = std::clamp(*size, spec.minimum, spec.maximum);
  apply(patch, true);
}
auto EdgeSmoothingEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::edge_smoothing)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::edge_smoothing) result.push_back({t, found->edge_smoothing});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> EdgeSmoothingEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}
void EdgeSmoothingEffectControls::apply(core::EdgeSmoothingPatch patch, bool commit) {
  if (refreshing_) return;
  if (commit && gesture_) gesture_.commit();
  if (gesture_.stale()) gesture_.release();
  if (!gesture_.begin_effects("Edit Edge Smoothing", [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
  core::EffectProperties properties; properties.edge_smoothing = patch;
  if (!gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) return;
  if (commit) gesture_.commit(); else previewed_();
}
void EdgeSmoothingEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void EdgeSmoothingEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
}
void EdgeSmoothingEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
