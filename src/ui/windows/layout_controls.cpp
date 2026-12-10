#include "layout_controls.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/property_commands.hpp"

namespace vecto::ui::windows {

LayoutControls::LayoutControls(core::EditorServices& editor, std::function<void()> changed,
               std::function<void()> preview, std::function<void(QString)> failed,
               QWidget* parent)
  : QScrollArea(parent), editor_(editor), changed_(std::move(changed)),
      preview_(std::move(preview)), failed_(std::move(failed)) {
  setObjectName("LayoutControls"); setFrameShape(QFrame::NoFrame); setWidgetResizable(true);
  auto* contents = new QWidget; setWidget(contents);
  auto* outer = new QVBoxLayout(contents); outer->setContentsMargins(4, 4, 4, 4); outer->setSpacing(6);
  fields_host_ = new QWidget(contents); outer->addWidget(fields_host_);
  fields_layout_ = new QVBoxLayout(fields_host_); fields_layout_->setContentsMargins(0, 0, 0, 0);
  fields_layout_->setSpacing(6);
  auto* variants = new QWidget(contents);
  auto* variants_layout = new QVBoxLayout(variants); variants_layout->setContentsMargins(4, 4, 4, 4);
  selector_ = new QComboBox(variants); selector_->setObjectName("LayoutVariantSelector");
  selector_->setToolTip("Optional size breakpoints: use different settings for narrow and wide artboards or parent Layouts. The first matching width/aspect range wins; otherwise Default Settings apply. Ordinary resizing and anchoring do not need a breakpoint.");
  variants_layout->addWidget(selector_);
  name_ = new QLineEdit(variants); name_->setPlaceholderText("Breakpoint name, e.g. Narrow"); variants_layout->addWidget(name_);
  connect(selector_, &QComboBox::currentIndexChanged, this, [this](int) {
    if (refreshing_) return; commit(); variant_ = selector_->currentData().toString().toStdString(); schema_.clear(); refresh();
  });
  connect(name_, &QLineEdit::editingFinished, this, [this] {
    if (!refreshing_ && !variant_.empty()) variant_action(core::LayoutEditAction::rename_variant);
  });
  auto* actions = new QGridLayout;
  const std::pair<const char*, core::LayoutEditAction> commands[] = {
      {"Add", core::LayoutEditAction::add_variant}, {"Duplicate", core::LayoutEditAction::duplicate_variant},
      {"Remove", core::LayoutEditAction::remove_variant}};
  for (int i = 0; i < 3; ++i) {
    auto* button = new QPushButton(commands[i].first, variants); const auto action = commands[i].second;
    if (!i) button->setToolTip("Add a size breakpoint, then set its width/aspect range and the Layout settings to use within that range.");
    actions->addWidget(button, i / 3, i % 3);
    connect(button, &QPushButton::clicked, this, [this, action] { variant_action(action); });
    if (i) variant_actions_.push_back(button);
  }
  variants_layout->addLayout(actions);
  variants_ = new CollapsibleAttributeSection("Size Breakpoints (Optional)", variants, contents);
  variants_->setExpanded(false); variants_->setToolTip(selector_->toolTip()); outer->addWidget(variants_);
  status_ = new QLabel(contents); status_->setWordWrap(true); outer->addWidget(status_); outer->addStretch();
}

bool LayoutControls::available(const core::EditorServices& editor) {
  return std::ranges::any_of(editor.session.inspected_selection().ordered, [&](const auto& id) {
    const auto parent = editor.session.document().parent_of(id);
    return core::layout_of(editor.session.document(), id) || (parent && core::layout_of(editor.session.document(), *parent));
  });
}

void LayoutControls::refresh() {
  if (refreshing_) return;
  const QScopedValueRollback refreshing(refreshing_, true);
  const auto& doc = editor_.session.document();
  const auto& sampled = editor_.session.displayed_document();
  const auto* layout = editor_.session.inspected_selection().ordered.size() == 1
      ? core::layout_of(doc, editor_.session.inspected_selection().ordered.front()) : nullptr;
  variants_->setVisible(layout != nullptr);
  selector_->clear(); selector_->addItem("Default Settings", QString{});
  if (layout) for (const auto& v : layout->variants) selector_->addItem(QString::fromStdString(v.name), QString::fromStdString(v.id));
  int index = selector_->findData(QString::fromStdString(variant_));
  if (index < 0) { index = 0; variant_.clear(); }
  selector_->setCurrentIndex(index); name_->setVisible(!variant_.empty());
  if (!variant_.empty()) name_->setText(selector_->currentText());
  for (auto* button : variant_actions_) button->setEnabled(!variant_.empty());
  std::map<std::string, core::LayoutProperty> properties;
  std::vector<std::string> order;
  bool locked = false;
  for (const auto& id : editor_.session.inspected_selection().ordered) {
    locked |= doc.effective_lock(id, core::LockScope::transform);
    for (auto p : core::layout_properties(sampled, id)) {
      const auto& key = p.info.property;
      if (key.starts_with("layout.variant.") && (variant_.empty() || !key.starts_with("layout.variant." + variant_ + "."))) continue;
      if (!variant_.empty() && key.starts_with("layout.") && !key.starts_with("layout.variant.")) continue;
      const auto parent = doc.parent_of(id);
      if (key.starts_with("layout_item.") && (!parent || !core::layout_of(doc, *parent))) continue;
      if (!properties.contains(key)) order.push_back(key);
      properties.try_emplace(key, std::move(p));
    }
  }
  track_counts_.fill(0);
  for (const auto& key : order) if (const auto track = track_address(key))
    track_counts_[track->first] = std::max(track_counts_[track->first], track->second + 1);
  for (std::size_t axis = 0; axis < 2; ++axis)
    track_selection_[axis] = std::min(track_selection_[axis], std::max(0, track_counts_[axis] - 1));
  std::erase_if(order, [&](const auto& key) {
    const auto track = track_address(key);
    if (!track || track->second == track_selection_[track->first]) return false;
    properties.erase(key); return true;
  });
  std::string schema;
  for (const auto count : track_counts_) schema += std::to_string(count) + ":";
  for (const auto& [id, p] : properties) schema += id + "\n";
  // A column-count scrub changes the track schema. Keep its editor alive and
  // connected until commit/cancel, rather than replacing it during the gesture.
  if (!gesture_ && schema != schema_) { rebuild(properties, order); schema_ = std::move(schema); }
  setEnabled(!properties.empty() && !locked);
  std::vector<std::string_view> displayed_properties;
  for (const auto& row : rows_) displayed_properties.push_back(row.id);
  const auto descriptors = editor_.properties.common_properties({}, displayed_properties);
  for (auto& row : rows_) {
    const auto d = std::ranges::find(descriptors, row.id, &core::PropertyDescriptor::id);
    if (d == descriptors.end()) continue;
    if (row.number) {
      std::optional<double> number;
      if (d->common_value) if (const auto* value = std::get_if<double>(&*d->common_value)) number = *value;
      set_numeric_mixed(*row.number->editor(), d->mixed, number);
    } else if (row.check) {
      const QSignalBlocker blocker(row.check);
      row.check->setCheckState(d->mixed ? Qt::PartiallyChecked :
          d->common_value && std::get<bool>(*d->common_value) ? Qt::Checked : Qt::Unchecked);
    } else if (row.combo) {
      const QSignalBlocker blocker(row.combo);
      set_combo_choice(*row.combo, &*d);
      refresh_choices(row, sampled);
    }
    if (row.id == "layout_item.stored_frame") {
      const bool optional = std::ranges::any_of(editor_.session.inspected_selection().ordered, [&](const auto& id) {
        const auto source = core::layout_content_source(sampled, id);
        return sampled.find_primitive(source) || sampled.find_path(source) || sampled.raster.find_image(source);
      });
      row.check->setEnabled(optional);
      if (!optional) row.check->setToolTip("Nulls, rigs, and text retain a stable measurement frame. Use Fit to Content to recapture it.");
    }
    row.key->refresh();
  }
  refresh_visibility(descriptors);
  QStringList messages;
  for (const auto& selected : editor_.session.inspected_selection().ordered) {
    const auto id = core::layout_of(sampled, selected) ? std::optional{selected} : sampled.parent_of(selected);
    if (!id || !core::layout_of(sampled, *id)) continue;
    const auto result = core::evaluate_layout(sampled, *id);
    if (size_readout_ && layout) size_readout_->setText(QString("%1 × %2").arg(result.frame.width, 0, 'f', 1).arg(result.frame.height, 0, 'f', 1));
    if (!result.active_variant.empty()) {
      const auto* active_layout = core::layout_of(sampled, *id);
      const auto v = std::ranges::find(active_layout->variants, result.active_variant, &core::LayoutVariant::id);
      if (v != active_layout->variants.end()) messages << "Active breakpoint: " + QString::fromStdString(v->name);
    }
    for (const auto& text : result.diagnostics) messages << QString::fromStdString(text);
  }
  if (size_readout_) size_readout_->setVisible(layout != nullptr);
  messages.removeDuplicates(); status_->setText(messages.join('\n')); status_->setVisible(!messages.empty());
}

double LayoutControls::number(const core::AnimationValue& value) {
  if (const auto* n = std::get_if<double>(&value)) return *n;
  if (const auto* n = std::get_if<std::int64_t>(&value)) return static_cast<double>(*n);
  return 0;
}

std::string LayoutControls::leaf(const std::string& id) { return id.substr(id.find_last_of('.') + 1); }

std::optional<std::pair<std::size_t, int>> LayoutControls::track_address(const std::string& id) {
  for (std::size_t axis = 0; axis < 2; ++axis) {
    const std::string marker = axis ? ".row." : ".column.";
    const auto start = id.find(marker);
    if (start != id.npos) {
      const auto number = start + marker.size();
      return std::pair{axis, QString::fromStdString(id.substr(number, id.find('.', number) - number)).toInt()};
    }
  }
  return {};
}

QString LayoutControls::choice_label(const std::string& id, const QString& value) {
  const bool item = id.starts_with("layout_item.");
  if (id.ends_with("_policy")) {
    if (value == "Fixed") return "Custom";
    if (value == "Fill") return item ? "Expand" : "Fill Parent";
    if (value == "Hug") return item ? "Fit Content" : "Fit Children";
    if (value == "Percentage") return "Percent";
  }
  if (value == "Anchored") return "Anchors";
  if (value == "Uniform Fit") return "Fit (Keep Aspect)";
  if (value == "Uniform Cover") return "Cover (Keep Aspect)";
  return value;
}

void LayoutControls::finish(const core::ActionResult& result) { if (!result.ok) failed_(QString::fromStdString(result.message)); if (changed_) changed_(); }

void LayoutControls::commit() { if (!refreshing_) gesture_.commit(); }

void LayoutControls::cancel() { if (!refreshing_) gesture_.cancel(); }

void LayoutControls::variant_action(core::LayoutEditAction action) {
  commit(); const auto result = editor_.creation.edit_layout(action, variant_, action == core::LayoutEditAction::add_variant ? std::string{} : name_->text().toStdString());
  if (result.ok && (action == core::LayoutEditAction::add_variant || action == core::LayoutEditAction::duplicate_variant)) variant_ = result.message;
  if (result.ok && action == core::LayoutEditAction::remove_variant) variant_.clear();
  schema_.clear(); finish(result);
}

void LayoutControls::rebuild(const std::map<std::string, core::LayoutProperty>& properties,
                                    const std::vector<std::string>& order) {
  for (const auto& group : groups_) folds_[group.id] = group.section->expanded();
  rows_.clear(); groups_.clear(); fit_ = nullptr; size_readout_ = nullptr;
  track_selectors_.fill(nullptr);
  while (fields_layout_->count()) {
    auto* item = fields_layout_->takeAt(0);
    if (auto* widget = item->widget()) {
      // Rebuild can run inside activated/editingFinished. Qt still needs the
      // emitting control when that signal returns. Retire callbacks and names
      // before hiding it, then let the event loop perform the destruction.
      for (auto* child : widget->findChildren<QObject*>()) {
        QObject::disconnect(child, nullptr, this, nullptr);
        child->blockSignals(true); child->setObjectName({});
      }
      widget->hide(); widget->deleteLater();
    }
    delete item;
  }
  const auto group_name = [](const std::string& id) -> std::string {
    const auto key = leaf(id);
    if (id.starts_with("layout.variant.") && id.find(".override.") == std::string::npos) return "Breakpoint Range";
    if (key == "column_sizing" || id.find(".column.") != id.npos) return "Column Tracks";
    if (key == "row_sizing" || id.find(".row.") != id.npos) return "Row Tracks";
    if (key == "mode" || key == "columns" || key == "clip_content" || key == "managed") return "Container";
    if (key.starts_with("min_")) return "Minimum Size";
    if (key.starts_with("max_")) return "Maximum Size";
    if (key.starts_with("padding_")) return "Padding";
    if (key == "gap" || key == "line_gap") return "Spacing";
    if (key.ends_with("align") || key.starts_with("anchor_")) return "Alignment";
    if (key.starts_with("frame_") || key == "stored_frame") return "Reference Frame";
    return "Size";
  };
  const auto label_for = [](const core::LayoutProperty& p) {
    const auto key = leaf(p.info.property); const bool item = p.info.property.starts_with("layout_item.");
    if (p.info.property.starts_with("layout.variant.") && p.info.property.find(".override.") == std::string::npos)
      return QString::fromUtf8(p.info.label.data(), static_cast<int>(p.info.label.size()));
    if (key == "width_policy") return QString(item ? "Horizontal" : "Width");
    if (key == "height_policy") return QString(item ? "Vertical" : "Height");
    if (key == "width" || key == "min_width" || key == "max_width" || key == "frame_width") return QString("Width");
    if (key == "height" || key == "min_height" || key == "max_height" || key == "frame_height") return QString("Height");
    if (key.starts_with("padding_")) { auto value = QString::fromStdString(key.substr(8)); value[0] = value[0].toUpper(); return value; }
    if (key == "anchor_x") return QString("Horizontal");
    if (key == "anchor_y") return QString("Vertical");
    return QString::fromUtf8(p.info.label.data(), static_cast<int>(p.info.label.size()));
  };
  for (const bool item_section : {false, true}) {
    for (const auto* title : {"Container", "Breakpoint Range", "Size", "Column Tracks", "Row Tracks", "Spacing", "Padding", "Alignment", "Minimum Size", "Maximum Size", "Reference Frame"}) {
      std::vector<std::string> keys;
      for (const auto& id : order) if (id.starts_with("layout_item.") == item_section && group_name(id) == title) keys.push_back(id);
      if (keys.empty()) continue;
      const auto group_id = std::string(item_section ? "item." : "layout.") + title;
      auto* body = new QWidget(fields_host_);
      auto* grid = new QGridLayout(body); grid->setContentsMargins(4, 4, 4, 4); grid->setHorizontalSpacing(6); grid->setVerticalSpacing(4);
      grid->setColumnStretch(0, 1); grid->setColumnStretch(1, 1);
      QString heading = QString::fromUtf8(title);
      if (item_section && (properties.contains("layout.mode") || !variant_.empty())) heading.prepend("In Parent · ");
      if (!item_section && !variant_.empty()) heading.prepend("Breakpoint · ");
      auto* section = new CollapsibleAttributeSection(heading, body, fields_host_);
      section->setProperty("layoutGroup", QString::fromStdString(group_id));
      const std::string group_title{title};
      const bool basic = group_title != "Minimum Size" && group_title != "Maximum Size" && group_title != "Reference Frame";
      section->setExpanded(folds_.contains(group_id) ? folds_.at(group_id) : basic);
      const auto group_index = groups_.size(); groups_.push_back({group_id, section, grid});
      fields_layout_->addWidget(section);
      int line = 0, column = 0;
      if (group_title == "Column Tracks" || group_title == "Row Tracks") {
        const std::size_t axis = group_title == "Row Tracks" ? 1 : 0;
        auto* selector = new QComboBox(body); track_selectors_[axis] = selector;
        selector->setObjectName(axis ? "LayoutRowSelector" : "LayoutColumnSelector");
        selector->setAccessibleName(axis ? "Edit Row" : "Edit Column");
        selector->setToolTip("Choose the ordinal track to edit. Sizes and weights keep their track number when children are reordered.");
        for (int i = 0; i < track_counts_[axis]; ++i) selector->addItem(QString(axis ? "Row %1" : "Column %1").arg(i + 1));
        selector->setCurrentIndex(track_selection_[axis]); grid->addWidget(selector, line++, 0, 1, 2);
        connect(selector, &QComboBox::activated, this, [this, axis](int index) {
          if (refreshing_) return; commit(); track_selection_[axis] = index; schema_.clear(); refresh();
        });
      }
      for (const auto& id : keys) {
        const auto& p = properties.at(id); Row row; row.id = id; row.group = group_index;
        row.host = new QWidget(body); auto* host_layout = new QHBoxLayout(row.host); host_layout->setContentsMargins(0, 0, 0, 0); host_layout->setSpacing(6);
        QWidget* field{}; const auto label = label_for(p);
        if (!p.info.choices.empty()) {
          if (column) { ++line; column = 0; }
          row.combo = new QComboBox(row.host);
          auto choices = QString::fromUtf8(p.info.choices.data(), static_cast<int>(p.info.choices.size())).split('|');
          if (id == "layout_item.content") { choices.removeAll("Fill"); choices.prepend("Fill"); }
          for (const auto& choice : choices) row.combo->addItem(choice_label(id, choice), choice);
          initialize_property(row.combo, row.combo->findData(QString::fromStdString(std::get<std::string>(p.default_value))));
          host_layout->addWidget(new QLabel(label, row.host)); host_layout->addWidget(row.combo, 1);
          grid->addWidget(row.host, line++, 0, 1, 2); field = row.combo;
          connect(row.combo, &QComboBox::activated, this, [this, id, combo = row.combo](int) {
            if (!refreshing_) { commit(); finish(editor_.properties.set_properties({{id, combo->currentData().toString().toStdString()}}, "Set Layout")); }
          });
        } else if (std::holds_alternative<bool>(p.value)) {
          if (column) { ++line; column = 0; }
          row.check = new MixedStateCheckBox(label, row.host); initialize_property(row.check, std::get<bool>(p.default_value));
          host_layout->addWidget(row.check); grid->addWidget(row.host, line++, 0, 1, 2); field = row.check;
          connect(row.check, &QCheckBox::clicked, this, [this, id](bool value) {
            if (!refreshing_) { commit(); finish(editor_.properties.set_properties({{id, value}}, "Set Layout")); }
          });
        } else {
          const bool integer = std::holds_alternative<std::int64_t>(p.value);
          row.number = make_numeric_field(label, number(p.default_value), {.minimum=p.info.minimum, .maximum=p.info.maximum,
              .decimals=integer ? 0 : 3, .step=1, .fine=integer ? 1 : .1}, row.host);
          auto* spin = row.number->editor(); field = spin;
          spin->setEditingCanceledCallback([this] { cancel(); });
          host_layout->addWidget(row.number); grid->addWidget(row.host, line, column++); if (column == 2) { column = 0; ++line; }
          connect(spin, &QDoubleSpinBox::valueChanged, this, [this, id](double value) {
            if (refreshing_ || !gesture_.begin("Edit Layout") || !gesture_.check(editor_.properties.stream_properties({{id, value}}))) return;
            if (preview_) preview_();
          });
          connect(spin, &QDoubleSpinBox::editingFinished, this, [this] { commit(); });
        }
        field->setObjectName(QString::fromStdString(id)); field->setAccessibleName(label);
        field->setToolTip(item_section ? "Child sizing inside its parent Layout. Expand shares remaining space; Content controls how artwork fills that space."
                                      : "Fill Parent follows the artboard or parent Layout. Custom uses the specified size. Fit Children measures the children.");
        const auto key = leaf(id);
        if (key.starts_with("padding_")) field->setToolTip("Inset between the Layout frame and its children.");
        if (key == "gap") field->setToolTip("Space between neighboring children.");
        if (key == "line_gap") field->setToolTip("Space between rows in Grid or Wrap.");
        if (key == "column_sizing" || key == "row_sizing") field->setToolTip("Automatic uses ordinary Layout sizing. Fixed gives each track its own size. Balanced divides the available space by relative weight, after padding and gaps. Set children to Expand to fill their tracks; use Stretch or Fit to scale text instead of reflowing it.");
        if (track_address(id)) {
          field->setToolTip(key == "weight" ? "Relative share in Balanced mode: weights 2, 1, 1 reserve half the space for the first track. Key this value or drive Row/Column Weights from the Fields tab. All-zero weights use equal shares."
              : "Track size in document units, used in Fixed mode. Set children to Expand to use this space.");
          if (key == "weight" && row.number) { row.number->editor()->setScrubStep(.1); row.number->editor()->setScrubModifierSteps(.01, 1); }
        }
        if (key.starts_with("min_")) field->setToolTip("Minimum allocated size. Content can overflow if the parent is smaller.");
        if (key.starts_with("max_")) field->setToolTip("Maximum allocated size, including when expanding to fill available space.");
        if (key == "managed") field->setToolTip("Let the parent Layout arrange this object. Disable to place it freely.");
        if (key.ends_with("align") || key.starts_with("anchor_")) field->setToolTip("Align content within the available space on this axis.");
        if (id.ends_with("content")) field->setToolTip("How artwork uses its allocated box. Choose Expand or a Custom size above to give it more space; Fit Content makes a box the same size as the artwork, so Stretch has no visible effect. Fill resizes supported shapes and reflows text; Stretch scales geometry; Fit and Cover keep aspect ratio; Keep Size only moves artwork.");
        if (key.starts_with("frame_")) field->setToolTip("Local box used to measure and fit this Layout item. A stable reference frame prevents internal rig animation from moving neighboring items. Fit to Content recaptures the box.");
        if (id.ends_with("stored_frame")) field->setToolTip("Use a stable measurement rectangle instead of live local content bounds. Object Position and animation never resize this frame.");
        row.key = authored_property_key(editor_, id, changed_, failed_, field, row.host);
        row.key->setBeforeCommand([this] { commit(); }); rows_.push_back(row);
      }
      if (column) ++line;
      if (!item_section && std::string(title) == "Size") {
        size_readout_ = new QLabel(body); size_readout_->setObjectName("LayoutActualSize");
        size_readout_->setToolTip("Evaluated size in document units. Fill Parent responds to artboard or parent Layout resizing.");
        grid->addWidget(size_readout_, line++, 0, 1, 2);
      }
      if (item_section && std::string(title) == "Reference Frame") {
        fit_ = new QPushButton("Fit to Content", body); grid->addWidget(fit_, line++, 0, 1, 2);
        fit_->setToolTip("Recapture the measurement frame. Preserves artwork and uses active tracks and Auto Key.");
        connect(fit_, &QPushButton::clicked, this, [this] { commit(); finish(editor_.creation.edit_layout(core::LayoutEditAction::fit_item_frame)); });
      }
    }
  }
}

void LayoutControls::refresh_choices(Row& row, const core::Document& sampled) {
  auto* model = qobject_cast<QStandardItemModel*>(row.combo->model()); if (!model) return;
  if (row.id == "layout_item.content") {
    const bool supported = std::ranges::any_of(editor_.session.inspected_selection().ordered, [&](const auto& id) { return core::layout_resize_supported(sampled, id); });
    if (auto* option = model->item(row.combo->findData("Resize Frame"))) {
      option->setEnabled(supported);
      option->setToolTip(supported ? "Resize shapes or reflow text without changing font size" : "No resizable frame. Fill can stretch this artwork instead.");
    }
  }
  if (!row.id.ends_with("_policy")) return;
  const bool horizontal = row.id.ends_with("width_policy");
  const bool has_provider = std::ranges::any_of(editor_.session.inspected_selection().ordered, [&](const auto& id) {
    const auto parent = sampled.parent_of(id);
    if (row.id.starts_with("layout_item.")) {
      if (!parent || !core::layout_of(sampled, *parent)) return false;
      const auto settings = core::evaluate_layout(sampled, *parent).settings;
      if (horizontal && settings.column_sizing != core::LayoutTrackSizing::automatic &&
          (settings.mode == core::LayoutMode::row || settings.mode == core::LayoutMode::grid)) return true;
      if (!horizontal && settings.row_sizing != core::LayoutTrackSizing::automatic &&
          (settings.mode == core::LayoutMode::column || settings.mode == core::LayoutMode::grid)) return true;
      return (horizontal ? settings.width_policy : settings.height_policy) != core::LayoutSizing::hug;
    }
    return !parent || core::layout_of(sampled, *parent);
  });
  for (const auto* value : {"Fill", "Percentage"}) if (auto* option = model->item(row.combo->findData(value))) {
    option->setEnabled(has_provider);
    option->setToolTip(has_provider ? "Uses available space in the artboard or parent Layout" : "Requires a definite parent size. Fit Children cannot supply a size on this axis.");
  }
}

void LayoutControls::refresh_visibility(const std::vector<core::PropertyDescriptor>& descriptors) {
  const auto uses = [&](const std::string& id, const core::PropertyValue& value) {
    const auto d = std::ranges::find(descriptors, id, &core::PropertyDescriptor::id);
    return d != descriptors.end() && (d->mixed || (d->common_value && *d->common_value == value));
  };
  std::vector<bool> visible(groups_.size());
  for (const auto& row : rows_) {
    const auto key = leaf(row.id); const auto prefix = row.id.substr(0, row.id.size() - key.size());
    bool show = true;
    const bool condition = row.id.starts_with("layout.variant.") && row.id.find(".override.") == std::string::npos;
    if (!condition) {
      if (key == "width" || key == "height") show = uses(prefix + key + "_policy", std::string("Fixed"));
      if (key == "width_percent") show = uses(prefix + "width_policy", std::string("Percentage"));
      if (key == "height_percent") show = uses(prefix + "height_policy", std::string("Percentage"));
      if (key == "columns") show = uses(prefix + "mode", std::string("Grid"));
      if (key == "column_sizing" || key == "row_sizing" || track_address(row.id)) {
        const auto address = track_address(row.id);
        const bool vertical = address ? address->first == 1 : key == "row_sizing";
        const auto root = address ? row.id.substr(0, row.id.find(vertical ? ".row." : ".column.") + 1) : prefix;
        show = uses(root + "mode", std::string(vertical ? "Vertical" : "Horizontal")) || uses(root + "mode", std::string("Grid"));
        if (address) show &= uses(root + (vertical ? "row_sizing" : "column_sizing"), std::string(key == "weight" ? "Balanced" : "Fixed"));
        else if (auto* selector = track_selectors_[vertical ? 1 : 0])
          selector->setVisible(show && (uses(root + key, std::string("Fixed")) || uses(root + key, std::string("Balanced"))));
      }
      if (key == "line_gap") show = uses(prefix + "mode", std::string("Grid")) || uses(prefix + "mode", std::string("Wrap"));
      if (key == "gap" || key == "main_align" || key == "cross_align")
        show = uses(prefix + "mode", std::string("Horizontal")) || uses(prefix + "mode", std::string("Vertical")) || uses(prefix + "mode", std::string("Grid")) || uses(prefix + "mode", std::string("Wrap"));
      if (key == "main_align" || key == "cross_align") {
        const auto mode = std::ranges::find(descriptors, prefix + "mode", &core::PropertyDescriptor::id);
        const bool vertical = uses(prefix + "mode", std::string("Vertical"));
        const bool main = key == "main_align";
        const QString label = mode != descriptors.end() && mode->mixed ? (main ? "Along Flow" : "Across Flow")
            : (main != vertical ? "Horizontal" : "Vertical");
        if (auto* text = row.host->findChild<QLabel*>()) text->setText(label);
        if (row.combo) row.combo->setAccessibleName(label + " Alignment");
      }
    }
    if (row.id.starts_with("layout_item.") && key != "managed") show &= uses("layout_item.managed", true);
    row.host->setVisible(show); visible[row.group] = visible[row.group] || show;
  }
  for (std::size_t i = 0; i < groups_.size(); ++i) groups_[i].section->setVisible(visible[i]);
  if (fit_) fit_->setVisible(uses("layout_item.managed", true));
}

}  // namespace vecto::ui::windows
