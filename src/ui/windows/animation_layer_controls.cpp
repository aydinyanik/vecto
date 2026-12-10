#include "animation_layer_controls.hpp"

#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "mixed_value_widgets.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtCore/QSignalBlocker>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>

namespace vecto::ui::windows {

AnimationLayerControls::AnimationLayerControls(core::EditorServices& editor, std::function<void()> changed,
                                               std::function<void()> preview, std::function<void(QString)> failed,
                                               QWidget* parent)
    : QScrollArea(parent), editor_(editor), changed_(std::move(changed)),
      preview_(std::move(preview)), failed_(std::move(failed)) {
  setObjectName("animationLayerAttributes");
  setFrameShape(QFrame::NoFrame);
  setWidgetResizable(true);
  auto* content = new QWidget(this);
  auto* layout = new QVBoxLayout(content);
  layout->setContentsMargins(8, 8, 8, 8);
  layout->setSpacing(6);

  auto* form = new QFormLayout;
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  name_ = new QLineEdit(content);
  name_->setObjectName("animation.layer.name");
  name_->setAccessibleName("Layer name");
  bind_attribute_help(name_, QStringLiteral("animation.layer.name"));
  form->addRow("Name", name_);
  connect(name_, &QLineEdit::editingFinished, this, [this] {
    if (refreshing_ || !target_) return;
    const auto* layer = editor_.session.document().find_animation_layer(*target_);
    const auto text = name_->text().trimmed().toStdString();
    if (!layer || layer->name == text) return;
    report(editor_.timeline.rename_animation_layer(*target_, text));
    changed_();
    refresh();
  });
  root_ = new QLabel(content);
  root_->setObjectName("animation.layer.root");
  bind_attribute_help(root_, QStringLiteral("animation.layer.root"));
  form->addRow("Root", root_);
  layout->addLayout(form);

  const auto layer_address = [this](std::string_view property) {
    return [this, property] {
      std::vector<core::AnimationPropertyAddress> addresses;
      for (const auto& layer : targets_) addresses.push_back({layer, std::string(property)});
      return addresses;
    };
  };
  const auto keyed_row = [&](QString label, std::string_view property, QWidget* field, bool stretch) {
    auto* row = new QWidget(content);
    auto* row_layout = new QHBoxLayout(row);
    row_layout->setContentsMargins(0, 0, 0, 0);
    row_layout->setSpacing(3);
    row_layout->addWidget(component_key(editor_, label, layer_address(property), changed_, failed_, row, field));
    row_layout->addWidget(field, stretch ? 1 : 0);
    if (!stretch) row_layout->addStretch();
    layout->addWidget(row);
  };

  auto* enabled = new MixedStateCheckBox("Enabled", content, true);
  enabled_ = enabled;
  enabled_->setObjectName("animation.layer.enabled");
  bind_attribute_help(enabled_, QStringLiteral("animation.layer.enabled"));
  keyed_row("Enabled", core::kAnimationLayerEnabled, enabled_, false);
  connect(enabled_, &QCheckBox::clicked, this, [this] {
    if (refreshing_ || targets_.empty()) return;
    after(editor_.timeline.set_animation_layer_enabled(targets_, enabled_->checkState() == Qt::Checked));
  });

  auto* blend_host = new QWidget(content);
  auto* blend_layout = new QHBoxLayout(blend_host);
  blend_layout->setContentsMargins(0, 0, 0, 0);
  blend_layout->setSpacing(3);
  blend_ = new QComboBox(blend_host);
  blend_->setObjectName("animation.layer.blend");
  blend_->setAccessibleName("Layer mode");
  blend_->addItem("Additive", QStringLiteral("additive"));
  blend_->addItem("Override", QStringLiteral("override"));
  bind_attribute_help(blend_, QStringLiteral("animation.layer.blend"));
  blend_layout->addWidget(component_key(editor_, "Mode", layer_address(core::kAnimationLayerBlend), changed_, failed_,
                                        blend_host, blend_));
  blend_layout->addWidget(new QLabel("Mode", blend_host));
  blend_layout->addWidget(blend_, 1);
  layout->addWidget(blend_host);
  connect(blend_, qOverload<int>(&QComboBox::activated), this, [this](int index) {
    if (refreshing_ || targets_.empty() || index < 0) return;
    const auto blend = core::parse_animation_layer_blend(blend_->itemData(index).toString().toStdString());
    if (blend) after(editor_.timeline.set_animation_layer_blend(targets_, *blend));
  });

  auto* weight_row = ui::make_numeric_field("Weight", 1, {
      .object_name = QStringLiteral("animation.layer.weight"),
      .minimum = 0, .maximum = 1, .decimals = 3, .step = 0.01, .fine = 0.001, .keyboard_tracking = false}, content);
  weight_ = weight_row->editor();
  bind_attribute_help(weight_, QStringLiteral("animation.layer.weight"));
  auto* weight_host = new QWidget(content);
  auto* weight_layout = new QHBoxLayout(weight_host);
  weight_layout->setContentsMargins(0, 0, 0, 0);
  weight_layout->setSpacing(3);
  weight_layout->addWidget(component_key(editor_, "Weight", layer_address(core::kAnimationLayerWeight),
                                         changed_, failed_, weight_host, weight_));
  weight_layout->addWidget(weight_row, 1);
  layout->addWidget(weight_host);
  weight_->setEditingCanceledCallback([this] { finish(true); });
  connect(weight_, &QDoubleSpinBox::editingFinished, this, [this] { finish(false); });
  connect(weight_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
    if (refreshing_ || targets_.empty() || !gesture_.begin("Set Layer Weight")) return;
    if (gesture_.check(editor_.timeline.set_animation_layer_weight(targets_, value))) preview_();
  });

  const auto button = [&](QString text, QString name, QWidget* parent) {
    auto* created = new QPushButton(text, parent);
    created->setObjectName(name);
    bind_attribute_help(created, name);
    return created;
  };
  const auto pair = [&](QPushButton* left, QPushButton* right) {
    auto* row = new QWidget(content);
    auto* row_layout = new QHBoxLayout(row);
    row_layout->setContentsMargins(0, 0, 0, 0);
    row_layout->setSpacing(6);
    row_layout->addWidget(left, 1);
    row_layout->addWidget(right, 1);
    layout->addWidget(row);
  };
  move_down_ = button("Move Down", QStringLiteral("animation.layer.move_down"), content);
  move_up_ = button("Move Up", QStringLiteral("animation.layer.move_up"), content);
  pair(move_down_, move_up_);
  connect(move_down_, &QPushButton::clicked, this, [this] {
    if (target_) after(editor_.timeline.move_animation_layer(*target_, -1));
  });
  connect(move_up_, &QPushButton::clicked, this, [this] {
    if (target_) after(editor_.timeline.move_animation_layer(*target_, 1));
  });
  zero_ = button("Zero Key", QStringLiteral("animation.layer.zero"), content);
  merge_ = button("Merge Down", QStringLiteral("animation.layer.merge_down"), content);
  pair(zero_, merge_);
  connect(zero_, &QPushButton::clicked, this, [this] {
    if (!targets_.empty()) after(editor_.timeline.zero_animation_layer_key(targets_));
  });
  connect(merge_, &QPushButton::clicked, this, [this] {
    if (target_) after(editor_.timeline.merge_animation_layer_down(*target_));
  });

  auto* mask_title = new QLabel("Mask", content);
  mask_title->setObjectName("animation.layer.mask");
  bind_attribute_help(mask_title, QStringLiteral("animation.layer.mask"));
  layout->addWidget(mask_title);
  mask_rows_ = new QWidget(content);
  mask_layout_ = new QVBoxLayout(mask_rows_);
  mask_layout_->setContentsMargins(0, 0, 0, 0);
  mask_layout_->setSpacing(4);
  layout->addWidget(mask_rows_);
  mask_add_ = button("Add Selected to Mask", QStringLiteral("animation.layer.mask.add"), content);
  layout->addWidget(mask_add_);
  connect(mask_add_, &QPushButton::clicked, this, [this] {
    if (!target_) return;
    const auto& document = editor_.session.document();
    const auto* layer = document.find_animation_layer(*target_);
    if (!layer) return;
    std::vector<core::Uuid> added;
    for (const auto& id : editor_.session.selection().ordered)
      if (core::animation_layer_contains(document, *layer, id) &&
          std::ranges::none_of(layer->mask, [&](const auto& entry) { return entry.owner == id; }))
        added.push_back(id);
    if (added.empty()) {
      if (failed_) failed_("Select objects inside the layer's root that are not in its Mask yet");
      return;
    }
    edit_mask([&](auto& mask) {
      for (const auto& id : added) mask.push_back({id, true, core::kAnimationLayerAllFamilies});
    });
  });

  delete_ = button("Delete Layer", QStringLiteral("animation.layer.delete"), content);
  layout->addWidget(delete_);
  connect(delete_, &QPushButton::clicked, this, [this] {
    if (!targets_.empty()) after(editor_.timeline.delete_animation_layer(targets_));
  });

  layout->addStretch();
  setWidget(content);
  refresh();
}

void AnimationLayerControls::refresh() {
  if (gesture_) return;
  refreshing_ = true;
  target_ = editor_.timeline.selected_animation_layer();
  targets_ = editor_.timeline.selected_animation_layers();
  const auto& document = editor_.session.document();
  std::vector<const core::AnimationLayer*> layers;
  for (const auto& id : targets_)
    if (const auto* layer = document.find_animation_layer(id)) layers.push_back(layer);
  const auto* layer = target_ ? document.find_animation_layer(*target_) : nullptr;
  widget()->setEnabled(layer != nullptr);
  const bool single = layers.size() == 1;
  // Name, order, merge and Mask belong to one layer.
  for (QWidget* field : {static_cast<QWidget*>(name_), static_cast<QWidget*>(move_down_),
                         static_cast<QWidget*>(move_up_), static_cast<QWidget*>(merge_), mask_rows_,
                         static_cast<QWidget*>(mask_add_)})
    field->setEnabled(single);
  if (layer) {
    const auto frame = editor_.timeline.current_frame();
    if (!name_->hasFocus()) name_->setText(single ? QString::fromStdString(layer->name) : QString{});
    name_->setPlaceholderText(single ? QString{} : QStringLiteral("%1 layers").arg(layers.size()));
    const auto root = document.name_of(layer->root);
    root_->setText(single ? QString::fromUtf8(root.data(), static_cast<qsizetype>(root.size()))
                          : QStringLiteral("%1 layers").arg(layers.size()));
    const auto all = [&](const auto& read) {
      return std::ranges::all_of(layers, [&](const auto* entry) { return read(*entry) == read(*layer); });
    };
    const auto enabled = [&](const core::AnimationLayer& entry) {
      return core::animation_layer_enabled_at(document, entry, frame);
    };
    const auto weight = [&](const core::AnimationLayer& entry) {
      return core::animation_layer_weight_at(document, entry, frame);
    };
    const auto blend = [&](const core::AnimationLayer& entry) {
      return core::animation_layer_blend_at(document, entry, frame);
    };
    enabled_->setCheckState(!all(enabled) ? Qt::PartiallyChecked : enabled(*layer) ? Qt::Checked : Qt::Unchecked);
    set_numeric_mixed(*weight_, !all(weight), weight(*layer));
    set_combo_mixed(*blend_, !all(blend), blend(*layer) == core::AnimationLayerBlend::override ? 1 : 0);
    // Zero keys exist only where the layer adds; Override fades with Weight.
    zero_->setEnabled(std::ranges::all_of(layers, [&](const auto* entry) {
      return !entry->tracks.empty() && blend(*entry) == core::AnimationLayerBlend::additive;
    }));
    const auto* below = core::animation_layer_merge_target(document, *layer);
    merge_->setText(below ? QStringLiteral("Merge Down into ") + QString::fromStdString(below->name)
                          : QStringLiteral("Merge Down into Base"));
    if (single) rebuild_mask(document, layer);
  }
  refreshing_ = false;
}

void AnimationLayerControls::rebuild_mask(const core::Document& document, const core::AnimationLayer* layer) {
  if (mask_layer_ == layer->id && mask_shown_ == layer->mask) return;
  mask_layer_ = layer->id;
  mask_shown_ = layer->mask;
  while (auto* item = mask_layout_->takeAt(0)) {
    if (auto* row = item->widget()) row->deleteLater();
    delete item;
  }
  if (layer->mask.empty()) {
    auto* empty = new QLabel("Empty: this layer holds nothing.", mask_rows_);
    empty->setWordWrap(true);
    mask_layout_->addWidget(empty);
    return;
  }
  for (const auto& entry : layer->mask) {
    const auto owner = entry.owner;
    auto* row = new QWidget(mask_rows_);
    auto* rows = new QVBoxLayout(row);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(1);
    auto* top = new QHBoxLayout;
    top->setSpacing(3);
    const auto name = document.name_of(owner);
    auto* label = new QLabel(QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())), row);
    top->addWidget(label, 1);
    auto* remove = new QPushButton("Remove", row);
    remove->setObjectName("animation.layer.mask.remove");
    bind_attribute_help(remove, QStringLiteral("animation.layer.mask.remove"));
    top->addWidget(remove);
    rows->addLayout(top);
    auto* bottom = new QHBoxLayout;
    bottom->setSpacing(6);
    const auto toggle = [&](QString text, QString help, bool on) {
      auto* box = new QCheckBox(text, row);
      box->setObjectName(help);
      box->setChecked(on);
      bind_attribute_help(box, help);
      bottom->addWidget(box);
      return box;
    };
    auto* children = toggle("Children", QStringLiteral("animation.layer.mask.children"), entry.children);
    auto* position = toggle("Pos", QStringLiteral("animation.layer.mask.position"),
                            entry.families & core::kAnimationLayerPosition);
    auto* rotation = toggle("Rot", QStringLiteral("animation.layer.mask.rotation"),
                            entry.families & core::kAnimationLayerRotation);
    auto* scale = toggle("Scale", QStringLiteral("animation.layer.mask.scale"), entry.families & core::kAnimationLayerScale);
    bottom->addStretch();
    rows->addLayout(bottom);
    mask_layout_->addWidget(row);
    const auto edit_entry = [this, owner](const std::function<void(core::AnimationLayerMaskEntry&)>& change) {
      edit_mask([&](auto& mask) {
        const auto found = std::ranges::find(mask, owner, &core::AnimationLayerMaskEntry::owner);
        if (found != mask.end()) change(*found);
      });
    };
    connect(children, &QCheckBox::clicked, this, [edit_entry](bool on) {
      edit_entry([on](auto& entry) { entry.children = on; });
    });
    const auto family = [this, edit_entry](QCheckBox* box, std::uint8_t bit) {
      connect(box, &QCheckBox::clicked, this, [edit_entry, bit](bool on) {
        edit_entry([on, bit](auto& entry) {
          entry.families = static_cast<std::uint8_t>(on ? entry.families | bit : entry.families & ~bit);
        });
      });
    };
    family(position, core::kAnimationLayerPosition);
    family(rotation, core::kAnimationLayerRotation);
    family(scale, core::kAnimationLayerScale);
    connect(remove, &QPushButton::clicked, this, [this, owner] {
      edit_mask([&](auto& mask) { std::erase_if(mask, [&](const auto& entry) { return entry.owner == owner; }); });
    });
  }
}

void AnimationLayerControls::edit_mask(const std::function<void(std::vector<core::AnimationLayerMaskEntry>&)>& change) {
  if (!target_) return;
  const auto* layer = editor_.session.document().find_animation_layer(*target_);
  if (!layer) return;
  auto mask = layer->mask;
  change(mask);
  const auto result = editor_.timeline.set_animation_layer_mask(*target_, std::move(mask));
  // A refused edit leaves the rows showing a state the layer does not have, so rebuild them.
  if (!result.ok) mask_layer_.reset();
  after(result);
}

void AnimationLayerControls::after(const core::ActionResult& result) {
  report(result);
  changed_();
  refresh();
}

void AnimationLayerControls::report(const core::ActionResult& result) {
  if (!result.ok && failed_) failed_(QString::fromStdString(result.message));
}

void AnimationLayerControls::finish(bool cancel) {
  if (cancel) gesture_.cancel();
  else gesture_.commit();
  changed_();
  refresh();
}

}  // namespace vecto::ui::windows
