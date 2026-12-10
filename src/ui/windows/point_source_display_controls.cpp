#include "point_source_display_controls.hpp"
#include "vecto/core/property_commands.hpp"

namespace vecto::ui::windows {

PointSourceDisplayControls::PointSourceDisplayControls(core::EditorServices& editor, bool generated,
    std::function<void()> changed, std::function<void(QString)> failed,
    QWidget* parent)
  : QWidget(parent), editor_(editor), generated_(generated),
      prefix_(generated ? "point_generator." : "point_cloud."),
      changed_(std::move(changed)), failed_(std::move(failed)) {
  const QString name = generated ? "PointGenerator" : "PointCloud";
  const core::PointCloudIntent defaults;
  setObjectName(name + "DisplayPage");
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(8, 8, 8, 8);
  const auto& size = *core::find_property_definition(prefix_ + "display_size");
  size_ = make_numeric_field("Point Size", defaults.display_size, {.object_name=name + ".display_size.value",
      .minimum=size.minimum, .maximum=size.maximum, .decimals=size.decimals, .step=size.step, .scrub=.1}, this);
  auto* number = size_->editor();
  number->setEditingCanceledCallback([this] { cancel(); });
  connect(number, &QDoubleSpinBox::valueChanged, this, [this](double value) {
    if (!refreshing_ && (gesture_ || begin())) stream("display_size", value);
  });
  connect(number, &QDoubleSpinBox::editingFinished, this, [this] { commit(); });
  layout->addWidget(size_);
  orientation_ = new MixedStateCheckBox("Show Orientation", this);
  orientation_->setObjectName(name + "ShowOrientation"); layout->addWidget(orientation_);
  bind_check_default(orientation_, defaults.show_orientation);
  connect(orientation_, &QCheckBox::clicked, this, [this](bool value) {
    finish(editor_.properties.set_properties({{prefix_ + "show_orientation", value}}, "Point Orientation"));
  });
  for (const auto& [field, property] : std::array<std::pair<QWidget*, const char*>, 2>{{
         {number, "display_size"}, {orientation_, "show_orientation"}}}) {
    auto* key = authored_property_key(editor_, prefix_ + property, changed_, failed_, field, this);
    key->setBeforeCommand([this] { commit(); }); keys_.push_back(key);
  }
  color_ = new CompactAppearanceColorControl(name + "Display", false,
      {[this] { return begin(); }, [this](core::Color value) { stream("display_color", value); },
       [this] { commit(); }, [this] { cancel(); }, {}}, this);
  color_->setDefaultValue(defaults.display_color); layout->addWidget(color_); layout->addStretch();
  color_->configureAnimation(editor_, [this] {
    std::vector<core::AnimationPropertyAddress> addresses;
    for (const auto& owner : editor_.properties.animation_property_targets(prefix_ + "display_color"))
      if (core::animatable_property_type(editor_.session.document(), owner, prefix_ + "display_color") == core::AnimationValueType::color)
        addresses.push_back({owner, prefix_ + "display_color"});
    return addresses;
  }, [this] { if (preview_) preview_(); }, failed_);
  refresh();
}

void PointSourceDisplayControls::set_preview(std::function<void()> preview) { preview_ = std::move(preview); }

void PointSourceDisplayControls::refresh() {
  refreshing_ = true;
  bool selected = false, locked = false;
  for (const auto& id : editor_.session.inspected_selection().ordered) {
    if (!(generated_ ? bool(editor_.session.document().find_point_generator(id)) : bool(editor_.session.document().find_point_cloud(id)))) continue;
    selected = true; locked |= editor_.session.document().effective_lock(id, core::LockScope::transform);
  }
  setEnabled(selected && !locked);
  for (const auto& value : editor_.properties.common_properties(prefix_)) {
    if (value.id == prefix_ + "display_size") {
      QSignalBlocker block(size_->editor());
      set_numeric_mixed(*size_->editor(), value.mixed, value.common_value
          ? std::optional{std::get<double>(*value.common_value)} : std::nullopt);
    } else if (value.id == prefix_ + "show_orientation") {
      QSignalBlocker block(orientation_);
      orientation_->setCheckState(value.mixed ? Qt::PartiallyChecked :
          value.common_value && std::get<bool>(*value.common_value) ? Qt::Checked : Qt::Unchecked);
    } else if (value.id == prefix_ + "display_color") {
      if (value.common_value) color_->setColor(std::get<core::Color>(*value.common_value));
      color_->setMixedColor(value.mixed);
    }
  }
  for (auto* key : keys_) key->refresh();
  InspectorRefresh::refresh_animation(color_);
  refreshing_ = false;
}

bool PointSourceDisplayControls::begin() {
  return !refreshing_ && !editor_.session.transaction_active() && gesture_.begin("Point Display");
}

void PointSourceDisplayControls::stream(const char* property, core::PropertyValue value) {
  if (gesture_ && gesture_.check(editor_.properties.stream_properties({{prefix_ + property, std::move(value)}})) && preview_)
    preview_();
}

void PointSourceDisplayControls::commit() { gesture_.commit(); }

void PointSourceDisplayControls::cancel() { gesture_.cancel(); }

void PointSourceDisplayControls::finish(const core::ActionResult& result) {
  if (!result.ok) failed_(QString::fromStdString(result.message));
  changed_();
}

}  // namespace vecto::ui::windows
