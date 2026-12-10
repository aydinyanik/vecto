#include "freeform_gradient_controls.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "color_picker_support.hpp"

namespace vecto::ui::windows {
FreeformGradientControls::FreeformGradientControls(core::EditorServices& editor, Target target,
    std::function<void()> changed, std::function<void()> preview, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), target_(std::move(target)), changed_(std::move(changed)),
      preview_(std::move(preview)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("FreeformGradientControls"));
  auto* root = new QVBoxLayout(this); root->setContentsMargins(0, 0, 0, 0);
  list_ = new QListWidget(this); list_->setObjectName(QStringLiteral("FreeformGradientPoints"));
  list_->setAccessibleName(QStringLiteral("Gradient color points"));
  list_->setSelectionMode(QAbstractItemView::ExtendedSelection); list_->setMaximumHeight(144);
  root->addWidget(list_);
  connect(list_, &QListWidget::itemSelectionChanged, this, [this] {
    if (refreshing_ || !current_) return;
    std::vector<core::Uuid> ids;
    for (const auto* item : list_->selectedItems()) ids.push_back(core::Uuid{item->data(Qt::UserRole).toString().toStdString()});
    editor_.appearance.select_freeform_points(*current_, std::move(ids)); refresh(); if (preview_) preview_();
  });
  auto* actions = new QHBoxLayout;
  add_ = new QPushButton(QStringLiteral("Add Point"), this);
  remove_ = new QPushButton(QStringLiteral("Delete"), this);
  actions->addWidget(add_); actions->addWidget(remove_); root->addLayout(actions);
  connect(add_, &QPushButton::clicked, this, [this] {
    if (!current_) return;
    const auto all = points(false);
    edited(editor_.appearance.add_freeform_gradient_point(*current_, {.5, .5}, all.empty() ? core::Color{} : all.front().color));
  });
  connect(remove_, &QPushButton::clicked, this, [this] {
    if (current_) edited(editor_.appearance.delete_freeform_gradient_points(*current_, editor_.appearance.selected_freeform_points(*current_)));
  });
  color_ = new CompactAppearanceColorControl(QStringLiteral("Point Color"), true,
      AppearanceColorSampler::Callbacks{[this] { return begin(); }, [this](core::Color color) { editColor(color); },
        [this] { end(); }, [this] { end(true); }, {}}, this);
  color_->setObjectName(QStringLiteral("FreeformPointColor")); color_->setStableSamplingSource(true);
  color_->setSamplePreview([this](core::Color color) { editColor(color, true); });
  color_->configureAnimation(editor_, [this] { return addresses("color"); }, changed_, failed_);
  color_->configureExposure(editor_, [this] { return addresses("color"); }, preview_, failed_);
  root->addWidget(color_);
  auto* values = new QHBoxLayout;
  const std::array<const char*, 3> channels{"u", "v", "opacity"};
  const std::array<QString, 3> labels{QStringLiteral("U"), QStringLiteral("V"), QStringLiteral("Opacity")};
  for (std::size_t i = 0; i < numbers_.size(); ++i) {
    auto* field = numbers_[i] = new ui::ScrubbableDoubleSpinBox(this);
    const std::string channel = channels[i];
    field->setObjectName(QStringLiteral("FreeformPoint_") + QString::fromStdString(channel));
    field->setAccessibleName(QStringLiteral("Gradient point ") + labels[i]);
    field->setRange(0.0, 100.0); field->setDecimals(2); field->setSuffix(QStringLiteral("%"));
    field->setPrefix(labels[i] + QStringLiteral("  ")); field->setDefaultValue(i == 2U ? 100.0 : 50.0);
    field->setSingleStep(1.0); field->setScrubStep(1.0); field->setScrubModifierSteps(.1, 10.0);
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, channel](double value) {
      if (!refreshing_ && begin()) editNumber(channel, value / 100.0);
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { end(); });
    field->setEditingCanceledCallback([this] { end(true); });
    keys_.push_back(bind_authored_key(editor_, {.animatable = true, .label = field->accessibleName(),
        .addresses = [this, channel] { return addresses(channel); }}, changed_, failed_, field, this));
    values->addWidget(field);
  }
  root->addLayout(values);
  status_ = new QLabel(QStringLiteral("Rest-space UV · Object Bounds"), this); root->addWidget(status_);
  refresh();
}

FreeformGradientControls::~FreeformGradientControls() {
  const bool active = std::exchange(active_, false);
  if (active) (void)editor_.session.cancel_transaction();
  color_->cancelEditing();
}

std::vector<core::FreeformGradientPoint> FreeformGradientControls::points(bool selected_only) const {
  if (!current_) return {};
  const auto* entries = editor_.session.displayed_document().appearance.appearance_entries(current_->target);
  if (!entries) return {};
  const auto found = std::ranges::find(*entries, current_->entry, &core::AppearanceEntry::id);
  if (found == entries->end() || found->material.type != core::FillMaterialType::freeform_gradient) return {};
  auto result = found->material.freeform_points;
  if (selected_only) {
    const auto& selected = editor_.appearance.selected_freeform_points(*current_);
    std::erase_if(result, [&](const auto& point) { return std::ranges::find(selected, point.id) == selected.end(); });
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> FreeformGradientControls::addresses(std::string_view field) const {
  std::vector<core::AnimationPropertyAddress> result;
  if (current_) for (const auto& point : points(true)) result.push_back({current_->target.id,
      core::freeform_point_animation_property(current_->entry, point.id, field)});
  return result;
}

bool FreeformGradientControls::begin() {
  if (active_) return true;
  if (!current_ || points(true).empty()) return false;
  const auto result = editor_.session.begin_transaction("Edit Gradient Points");
  if (!result.ok) { failed_(QString::fromStdString(result.message)); return false; }
  gesture_target_ = current_; gesture_points_ = points(true); active_ = true; return true;
}

void FreeformGradientControls::end(bool cancel) {
  if (!active_) return;
  active_ = false; gesture_target_.reset(); gesture_points_.clear();
  edited(cancel ? editor_.session.cancel_transaction() : editor_.session.commit_transaction());
}

void FreeformGradientControls::edited(const core::ActionResult& result) {
  if (!result.ok) { end(true); failed_(QString::fromStdString(result.message)); return; }
  refresh();
  if (active_) { if (preview_) preview_(); } else if (changed_) changed_();
}

void FreeformGradientControls::editNumber(std::string_view field, double value) {
  if (!gesture_target_) return;
  auto values = gesture_points_;
  for (auto& point : values) {
    if (field == "u") point.uv.x = value;
    if (field == "v") point.uv.y = value;
    if (field == "opacity") point.opacity = value;
  }
  edited(editor_.appearance.edit_freeform_gradient_points(*gesture_target_, values, field));
}

void FreeformGradientControls::editColor(core::Color color, bool rgb_only) {
  if (!begin()) return;
  auto values = gesture_points_;
  for (auto& point : values) {
    const auto alpha = point.color.alpha; point.color = color;
    if (rgb_only) point.color.alpha = alpha;
  }
  edited(editor_.appearance.edit_freeform_gradient_points(*gesture_target_, values, "color"));
}

void FreeformGradientControls::refresh() {
  const auto target = target_();
  if (active_ && target != gesture_target_) { color_->cancelEditing(); end(true); }
  current_ = target;
  const auto all = points(false);
  setVisible(!all.empty());
  if (all.empty()) return;
  status_->setText(QStringLiteral("Rest-space UV · Object Bounds"));
  status_->setToolTip({});
  for (const auto& item : editor_.frame.scene().items) {
    const auto inspect = [&](const auto& entries) {
      for (const auto& entry : entries) if (entry.entry == current_->entry) {
        QStringList active, summary;
        for (const auto& id : item.modifiers) {
          const auto* bend = editor_.session.displayed_document().find_bend(id);
          if (!bend || !bend->enabled) continue;
          const auto kind = QString::fromUtf8(core::deformer_kind_name(bend->kind));
          if (!core::deformer_targets_material(bend->targets)) summary.push_back(kind + QStringLiteral(" · Geometry only; gradient bypassed"));
          else if (!core::deformer_has_material_point_map(*bend))
            summary.push_back(kind + QStringLiteral(" · ") + QString::fromUtf8(core::deformer_material_mapping_reason(*bend)));
          else { active.push_back(kind); summary.push_back(kind); }
        }
        if (entry.material_mesh) {
          const auto& mesh = *entry.material_mesh;
          status_->setText(mesh.folded || !mesh.coverage_valid
              ? QStringLiteral("Material map ambiguous · use U/V fields")
              : QStringLiteral("Material Mapping · %1 map(s)").arg(active.size()));
        }
        status_->setToolTip(summary.join(QStringLiteral(" → ")));
      }
    };
    inspect(item.appearance_program); for (const auto& style : item.style_program) inspect(style.entries);
  }
  if (active_) { for (auto* key : keys_) key->refresh(); return; }
  refreshing_ = true;
  const QSignalBlocker blocker(list_);
  bool structure = list_->count() != static_cast<int>(all.size());
  if (!structure) for (std::size_t i = 0; i < all.size(); ++i)
    structure |= list_->item(static_cast<int>(i))->data(Qt::UserRole).toString().toStdString() != all[i].id.text();
  if (structure) { list_->clear(); for (const auto& point : all) {
    auto* item = new QListWidgetItem(list_); item->setData(Qt::UserRole, QString::fromStdString(point.id.text()));
  } }
  if (points(true).empty()) editor_.appearance.select_freeform_points(*current_, {all.front().id});
  const auto selected = points(true);
  for (std::size_t i = 0; i < all.size(); ++i) {
    auto* item = list_->item(static_cast<int>(i));
    item->setText(QStringLiteral("Point %1").arg(i + 1U));
    QPixmap chip(16, 16); chip.fill(qt_color(all[i].color)); item->setIcon(QIcon(chip));
    item->setSelected(std::ranges::any_of(selected, [&](const auto& point) { return point.id == all[i].id; }));
  }
  add_->setEnabled(all.size() < 16U);
  remove_->setEnabled(!selected.empty() && all.size() - selected.size() >= 4U);
  color_->setEnabled(!selected.empty());
  if (!selected.empty()) {
    color_->setColor(selected.front().color);
    color_->setMixedColor(std::ranges::any_of(selected, [&](const auto& point) { return point.color != selected.front().color; }));
    color_->setEntryState(true, true);
  }
  const std::array<std::string_view, 3> channels{"u", "v", "opacity"};
  for (std::size_t i = 0; i < numbers_.size(); ++i) {
    numbers_[i]->setEnabled(!selected.empty());
    const QSignalBlocker number_blocker(numbers_[i]);
    show_component_numeric_mixed(*numbers_[i], editor_.session.displayed_document(), addresses(channels[i]), 100.0);
  }
  for (auto* key : keys_) key->refresh();
  refreshing_ = false;
}
}
