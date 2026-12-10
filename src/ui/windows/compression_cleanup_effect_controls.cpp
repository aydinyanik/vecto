#include "compression_cleanup_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "attribute_help.hpp"
#include "../field_menu_command.hpp"
#include "attribute_tooltips.hpp"
#include "mixed_value_widgets.hpp"
#include "property_layout.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/compression_analysis.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <map>

namespace vecto::ui::windows {
CompressionCleanupEffectControls::CompressionCleanupEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("CompressionCleanupEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0,0,0,0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  std::map<std::string, QWidget*, std::less<>> rows;
  for (const auto& spec : core::kCompressionCleanupParameters) {
    const auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
    const std::string id(spec.property);
    auto* wrapper = ui::make_numeric_field(label, core::CompressionCleanupSettings{}.*spec.member * spec.display_scale,
        {.accessible_name = QStringLiteral("Compression Cleanup ") + label,
         .minimum = spec.minimum * spec.display_scale, .maximum = spec.maximum * spec.display_scale,
         .decimals = 1, .step = spec.scrub_step,
         .suffix = spec.display_scale == 100 ? QStringLiteral(" %") : spec.spatial ? QString{} : QStringLiteral(" px")}, this);
    auto* field = wrapper->editor();
    field->setToolTip(attribute_tooltip(QStringLiteral("effect.item.") + QString::fromStdString(id)));
    bind(field, id);
    updates_.push_back([field,spec](const Entries& entries) {
      const double first = entries.front().settings.*spec.member;
      set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
          first * spec.display_scale);
    });
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this,spec](double value) {
      if (refreshing_ || !gesture_.begin_effects("Edit Compression Cleanup",
          [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
      core::CompressionCleanupPatch patch; patch.*spec.patch = value / spec.display_scale;
      core::EffectProperties properties; properties.compression_cleanup = patch;
      if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
    rows[id] = wrapper;
  }
  auto* detect = new QPushButton(QStringLiteral("Detect Settings"), this);
  detect->setObjectName("CompressionCleanupDetect"); bind_attribute_help(detect, "CompressionCleanupDetect");
  connect(detect, &QPushButton::clicked, this, [this, detect] { ui::run_field_menu_command(detect, this, [this] { detect_settings(); }); });
  detect_status_ = new QLabel(this); detect_status_->setObjectName("CompressionCleanupDetectStatus");
  detect_status_->setAccessibleName("Compression Cleanup detection result"); detect_status_->setWordWrap(true);
  bind_attribute_help(detect_status_, "CompressionCleanupDetectStatus"); detect_status_->hide();
  layout_->addWidget(detect); layout_->addWidget(detect_status_);
  for (const auto* id : {"compression_cleanup.strength", "compression_cleanup.edge_threshold",
           "compression_cleanup.dering", "compression_cleanup.deband"})
    layout_->addWidget(rows.at(id));
  layout_->addWidget(new AttributeGroupTitle(QStringLiteral("Block Grid"), this));
  for (const auto* id : {"compression_cleanup.block_size", "compression_cleanup.offset_x", "compression_cleanup.offset_y"})
    layout_->addWidget(rows.at(id));
  pair_property_rows(layout_, rows.at("compression_cleanup.offset_x"), rows.at("compression_cleanup.offset_y"));
  hide();
}
CompressionCleanupEffectControls::~CompressionCleanupEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool CompressionCleanupEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void CompressionCleanupEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  if (!effect || !active_ || effect->id != shown_effect_) detect_status_->hide();
  shown_effect_ = effect ? effect->id : core::Uuid{};
  active_ = effect && effect->type == core::EffectType::compression_cleanup;
  setVisible(active_); if (active_) refresh();
}
auto CompressionCleanupEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::compression_cleanup)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::compression_cleanup)
      result.push_back({t, found->compression_cleanup});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> CompressionCleanupEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}
void CompressionCleanupEffectControls::bind(QWidget* field, const std::string& property) {
  field->setObjectName(QString::fromStdString(property));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this,property] { return addresses(property); },
      .property = property}, [this] { refresh(); changed_(); }, failed_, this);
}
// Measures each selected effect's image or video at the current frame and
// applies the estimates in one undoable edit; Strength stays the user's mix.
void CompressionCleanupEffectControls::detect_settings() {
  if (gesture_) gesture_.commit();
  const auto& scene = editor_.evaluation.evaluator().scene();
  std::vector<std::pair<core::EffectSelection, core::CompressionEstimate>> estimates;
  for (const auto& t : targets()) {
    std::shared_ptr<const core::ImagePixels> pixels;
    for (const auto& item : scene.items)
      for (const auto& style : item.style_program)
        for (const auto& fx : style.effects)
          if (fx.effect == t.selection.effect && item.image_pixels) pixels = item.image_pixels;
    if (pixels && pixels->half_rgba.empty() && pixels->external) pixels = pixels->external->cpu_pixels();
    if (const auto estimate = pixels ? core::estimate_compression_cleanup(*pixels) : std::nullopt)
      estimates.emplace_back(t.selection, *estimate);
  }
  detect_status_->show();
  if (estimates.empty()) {
    detect_status_->setText(QStringLiteral("Detect Settings measures an image or video owner. Apply Compression Cleanup "
        "directly to the footage, and make sure its current frame has loaded."));
    return;
  }
  if (!gesture_.begin_effects("Detect Compression Settings", [this]() -> const Entries& { return gesture_start_ = targets(); }))
    return;
  for (const auto& [selection, estimate] : estimates) {
    core::EffectProperties properties; properties.compression_cleanup = estimate.settings;
    if (!gesture_.check(editor_.effects.set_effect_properties({selection}, properties))) return;
  }
  gesture_.commit();
  const auto& first = estimates.front().second;
  QStringList found;
  if (first.grid_found)
    found << QStringLiteral("Found %1 px blocks, offset %2, %3 px.").arg(*first.settings.block_size, 0, 'g', 3)
        .arg(*first.settings.offset_x, 0, 'g', 3).arg(*first.settings.offset_y, 0, 'g', 3);
  else
    found << QStringLiteral("No block grid in this frame; deblocking is kept minimal.");
  if (first.banding) found << QStringLiteral("Banding found; Deband is on.");
  if (estimates.size() < targets().size())
    found << QStringLiteral("Effects that are not on an image or video were left unchanged.");
  detect_status_->setText(found.join(' '));
}
void CompressionCleanupEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void CompressionCleanupEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
}
void CompressionCleanupEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
