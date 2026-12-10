#include "neighborhood_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "property_layout.hpp"
#include "window_header.hpp"
#include "vecto/core/effect_commands.hpp"
#include "menu_button.hpp"
#include "product_dialog.hpp"

namespace vecto::ui::windows {

NeighborhoodEffectControls::NeighborhoodEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed,
    std::function<void(QString)> failed, QWidget* parent)
  : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("NeighborhoodEffectControls"));
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  auto* root = new QVBoxLayout(this); root->setContentsMargins(0, 0, 0, 0); root->setSpacing(5);
  auto* top = new QHBoxLayout;
  size_ = combo("Neighborhood", "size", &Settings::size, &Patch::size,
      {QStringLiteral("3×3"), QStringLiteral("5×5"), QStringLiteral("7×7"), QStringLiteral("9×9")});
  top->addWidget(size_, 1);
  presets_ = new MenuButton(this); presets_->setObjectName("NeighborhoodPreset");
  presets_->setAccessibleName("Neighborhood preset");
  presets_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  preset_menu_ = new QMenu(presets_); presets_->setMenu(preset_menu_);
  connect(preset_menu_, &QMenu::aboutToShow, this, [this] { populate_presets(); });
  top->addWidget(presets_, 1); root->addLayout(top);
  auto* actions = new QHBoxLayout;
  auto* menu_button = new MenuButton(this); menu_button->setText("Matrix");
  menu_button->setObjectName("NeighborhoodMatrixMenu");
  auto* menu = new QMenu(menu_button); menu_button->setMenu(menu); setup_matrix_menu(*menu);
  actions->addWidget(menu_button);
  const auto command = [&](const char* name, auto callback) {
    auto* button = new QPushButton(name, this); button->setObjectName(QString("Neighborhood") + name);
    connect(button, &QPushButton::clicked, this, callback); actions->addWidget(button);
  };
  command("Reset", [this] { matrix_operation("Reset Matrix", MatrixAction::reset); });
  command("Undo", [this] { if (gesture_) commit(); const auto result = editor_.session.undo(); finish(result); });
  command("Normalize", [this] { matrix_operation("Normalize Matrix", MatrixAction::normalize); });
  root->addLayout(actions);
  matrix_ = new NeighborhoodMatrix(this); root->addWidget(matrix_);
  cell_value_ = numeric("Selected Weight", "weight", -10000, 10000, 0, .1);
  cell_value_->setRangeIndicatorVisible(false);
  bind(cell_value_, [this] { return cell_addresses(); }); root->addWidget(cell_value_);
  connect(cell_value_, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    if (refreshing_) return;
    Patch patch; for (std::size_t i = 0; i < core::kNeighborhoodCells; ++i)
      if (cell_selection_[i] && core::neighborhood_cell_visible(shown_.size, i)) patch.weights[i] = value;
    stream(patch);
  });
  connect(cell_value_, &QDoubleSpinBox::editingFinished, this, [this] { commit(); });
  cell_value_->setEditingCanceledCallback([this] { cancel(); });
  cell_value_->setResetCallback([this] {
    Patch patch; const Settings defaults;
    for (std::size_t i = 0; i < core::kNeighborhoodCells; ++i)
      if (cell_selection_[i] && core::neighborhood_cell_visible(shown_.size, i)) patch.weights[i] = defaults.weights[i];
    stream(patch); commit();
  });
  cell_selection_.set(core::kNeighborhoodCenter);
  for (std::size_t i = 0; i < core::kNeighborhoodCells; ++i) {
    auto* cell = matrix_->cells[i]; cell_value_->addScrubSurface(cell); cell->installEventFilter(this);
    bind(cell, [this, i] { return addresses(core::neighborhood_cell_field(i, mask_mode())); });
    bind_property_reset(cell, [this, i] {
      Patch patch;
      if (mask_mode()) patch.enabled[i] = Settings{}.enabled[i]; else patch.weights[i] = Settings{}.weights[i];
      apply(patch, "Reset Matrix Cell");
    });
  }
  auto* brush_header = new QHBoxLayout;
  brush_ = new QCheckBox("Edit · Matrix Brush", this); brush_->setObjectName("NeighborhoodBrushEdit");
  brush_header->addWidget(brush_); root->addLayout(brush_header);
  brush_row_ = new QWidget(this); auto* brush_layout = new QHBoxLayout(brush_row_);
  brush_layout->setContentsMargins(0, 0, 0, 0);
  brush_value_ = numeric("Value", "brushValue", -10000, 10000, -1, .1); brush_value_->setValue(-1);
  brush_value_->setProperty("animatable", false); brush_layout->addWidget(brush_value_, 1);
  brush_mode_ = new QComboBox(this); brush_mode_->setObjectName("NeighborhoodBrushMode");
  brush_mode_->addItems({"Set", "Add", "Subtract"}); bind_combo_default(brush_mode_, 0);
  brush_layout->addWidget(brush_mode_); root->addWidget(brush_row_); brush_row_->hide();
  connect(brush_, &QCheckBox::toggled, brush_row_, &QWidget::setVisible);
  combine_ = combo("Combine", "combine", &Settings::combine, &Patch::combine,
      {"Weighted Sum", "Average", "Minimum", "Maximum", "Median", "Range", "Difference", "Absolute Difference", "Product"});
  root->addWidget(labeled("Combine", combine_));
  normalize_ = combo("Normalize", "normalize", &Settings::normalize, &Patch::normalize, {"Auto", "None", "Custom"});
  normalize_->setToolTip("Auto divides weighted sums by their nonzero weight sum; zero-sum kernels use 1. Other modes use their natural aggregate.");
  root->addWidget(labeled("Normalize", normalize_));
  divisor_ = number("Divisor", "divisor", &Settings::divisor, &Patch::divisor, .000001, 1000000, .1);
  offset_ = number("Offset", "offset", &Settings::offset, &Patch::offset, -100, 100, .01);
  root->addWidget(divisor_); root->addWidget(offset_); pair_property_rows(root, divisor_, offset_);
  direction_ = number("Direction", "direction", &Settings::direction, &Patch::direction, -180, 180, 1);
  direction_->setSuffix(QStringLiteral("°")); root->addWidget(direction_);
  auto* directions = new QHBoxLayout;
  for (const auto& [text, angle] : std::array<std::pair<const char*, double>, 4>{{{"←",0}, {"→",180}, {"↑",90}, {"↓",-90}}}) {
    auto* button = new QPushButton(QString::fromUtf8(text), this);
    button->setAccessibleName(QStringLiteral("Shift %1").arg(QString::fromUtf8(text)));
    connect(button, &QPushButton::clicked, this, [this, angle] { Patch p; p.direction = angle; apply(p, "Set Sample Direction"); });
    bind(button, [this] { return addresses("neighborhood.direction"); });
    bind_property_reset(button, [this] { Patch p; p.direction = 0; apply(p, "Reset Sample Direction"); });
    directions->addWidget(button);
  }
  direction_buttons_ = new QWidget(this); direction_buttons_->setLayout(directions); root->addWidget(direction_buttons_);
  distance_ = number("Distance", "distance", &Settings::distance, &Patch::distance, 0, 100, .1);
  distance_->setToolTip("Spacing between matrix samples in owner-local pixels (0–100 px). Larger distances spread the same samples farther apart.");
  distance_->setSuffix(" px"); root->addWidget(distance_);
  depth_ = number("Depth", "depth", &Settings::depth, &Patch::depth, 0, 100, .1); root->addWidget(depth_);
  absolute_ = new MixedStateCheckBox("Absolute", this, true); absolute_->setObjectName("NeighborhoodAbsolute");
  bind(absolute_, [this] { return addresses("neighborhood.combine"); });
  const auto set_absolute = [this](bool value) { Patch p; p.combine = value ? core::NeighborhoodCombine::absolute_difference : core::NeighborhoodCombine::difference; apply(p, "Set Absolute Difference"); };
  connect(absolute_, &QCheckBox::clicked, this, set_absolute);
  bind_property_default(absolute_, true, set_absolute); root->addWidget(absolute_);
  root->addWidget(new AttributeGroupTitle(QStringLiteral("Result"), this));
  strength_ = number("Strength", "strength", &Settings::strength, &Patch::strength, 0, 10, .01);
  strength_->setToolTip("0 = original image, 1 = full effect. Values above 1 amplify the effect."); root->addWidget(strength_);
  root->addWidget(number("Result Gain", "gain", &Settings::gain, &Patch::gain, -100, 100, .01));
  root->addWidget(number("Result Offset", "result_offset", &Settings::result_offset, &Patch::result_offset, -100, 100, .01));
  clamp_ = new MixedStateCheckBox("Clamp Result", this, true); clamp_->setObjectName("NeighborhoodClamp");
  bind(clamp_, [this] { return addresses("neighborhood.clamp"); });
  const auto set_clamp = [this](bool value) { Patch p; p.clamp = value; apply(p, "Clamp Neighborhood Result"); };
  connect(clamp_, &QCheckBox::clicked, this, set_clamp); bind_property_default(clamp_, true, set_clamp);
  root->addWidget(clamp_);
}

NeighborhoodEffectControls::~NeighborhoodEffectControls() { if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction(); }

bool NeighborhoodEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }

void NeighborhoodEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_ && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::neighborhood_filter;
  setVisible(active_); if (active_) refresh();
}

auto NeighborhoodEffectControls::targets() const -> std::vector<Target> {
  std::vector<Target> result;
  for (const auto& selected : gesture_ ? gesture_.effects() : selected_()) {
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(selected.definition, selected.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, selected.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::neighborhood_filter)
      result.push_back({selected, found->neighborhood});
  }
  return result;
}

bool NeighborhoodEffectControls::mask_mode() const { return shown_.combine != core::NeighborhoodCombine::weighted_sum; }

std::vector<core::AnimationPropertyAddress> NeighborhoodEffectControls::addresses(std::string_view field) const {
  std::vector<core::AnimationPropertyAddress> result;
  if (active_) for (const auto& target : targets())
    result.push_back({target.selection.definition, core::effect_animation_property(target.selection.effect, field)});
  return result;
}

std::vector<core::AnimationPropertyAddress> NeighborhoodEffectControls::cell_addresses() const {
  std::vector<core::AnimationPropertyAddress> result;
  for (std::size_t i = 0; i < core::kNeighborhoodCells; ++i) if (cell_selection_[i] && core::neighborhood_cell_visible(shown_.size, i)) {
    const auto cell = addresses(core::neighborhood_cell_field(i)); result.insert(result.end(), cell.begin(), cell.end());
  }
  return result;
}

void NeighborhoodEffectControls::bind(QWidget* field, AnimationKeyButton::AddressProvider provider) {
  bindings_.leading(editor_, field, {.animatable = true, .addresses = std::move(provider)},
      [this] { refresh(); changed_(); }, failed_, this);
}

QWidget* NeighborhoodEffectControls::labeled(const char* label, QWidget* field) {
  auto* row = new QWidget(this); auto* layout = new QHBoxLayout(row); layout->setContentsMargins(0, 0, 0, 0);
  auto* caption = new QLabel(label, row); caption->setBuddy(field); layout->addWidget(caption); layout->addWidget(field, 1); return row;
}

ui::ScrubbableDoubleSpinBox* NeighborhoodEffectControls::numeric(const char* label, const char* name, double low, double high, double value, double step) {
  auto* field = new ui::ScrubbableDoubleSpinBox(this); field->setFieldLabel(label); field->setAccessibleName(label);
  field->setObjectName(QString("Neighborhood_") + name); field->setRange(low, high); field->setDefaultValue(value);
  field->setDecimals(3); field->setSingleStep(step); field->setScrubStep(step); field->setScrubModifierSteps(step / 10, step * 10);
  return field;
}

ui::ScrubbableDoubleSpinBox* NeighborhoodEffectControls::number(const char* label, const char* name, double Settings::* member,
    std::optional<double> Patch::* edit, double low, double high, double step) {
  auto* field = numeric(label, name, low, high, Settings{}.*member, step); numbers_.push_back({field, member});
  bind(field, [this, name] { return addresses(std::string("neighborhood.") + name); });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, edit](double value) {
    if (refreshing_) return; Patch p; p.*edit = value; stream(p);
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { commit(); });
  field->setEditingCanceledCallback([this] { cancel(); }); return field;
}

void NeighborhoodEffectControls::matrix_operation(const char* label, MatrixAction action, double fill) {
  if (gesture_) commit();
  if (!begin(label)) return;
  for (const auto& target : gesture_start_) {
    const auto& n = target.settings; Patch patch;
    double sum{}, magnitude{};
    for (std::size_t i = 0; i < core::kNeighborhoodCells; ++i) if (core::neighborhood_cell_visible(n.size, i)) {
      sum += n.weights[i]; magnitude += std::abs(n.weights[i]);
    }
    const double divisor = std::abs(sum) >= .000001 ? sum : magnitude > 0 ? magnitude : 1;
    for (std::size_t i = 0; i < core::kNeighborhoodCells; ++i) if (core::neighborhood_cell_visible(n.size, i)) {
      const int x = int(i % 9) - 4, y = int(i / 9) - 4;
      std::size_t from = i;
      if (action == MatrixAction::clockwise) from = core::neighborhood_cell(y, -x);
      if (action == MatrixAction::counterclockwise) from = core::neighborhood_cell(-y, x);
      if (action == MatrixAction::horizontal) from = core::neighborhood_cell(-x, y);
      if (action == MatrixAction::vertical) from = core::neighborhood_cell(x, -y);
      if (action >= MatrixAction::clockwise) { patch.weights[i] = n.weights[from]; patch.enabled[i] = n.enabled[from]; }
      else if (action == MatrixAction::reset) { patch.weights[i] = Settings{}.weights[i]; patch.enabled[i] = true; }
      else if (action == MatrixAction::normalize) patch.weights[i] = n.weights[i] / divisor;
      else if (action == MatrixAction::invert) patch.weights[i] = -n.weights[i];
      else if (n.combine == core::NeighborhoodCombine::weighted_sum) patch.weights[i] = action == MatrixAction::clear ? 0 : fill;
      else patch.enabled[i] = action != MatrixAction::clear && fill != 0;
    }
    if (!submit({target.selection}, patch)) return;
  }
  commit();
}

void NeighborhoodEffectControls::setup_matrix_menu(QMenu& menu) {
  const auto add = [&](const char* text, MatrixAction action) {
    auto* item = menu.addAction(text); item->setObjectName(QString("NeighborhoodMatrix_") + text);
    connect(item, &QAction::triggered, this, [this, text, action] { matrix_operation(text, action); });
  };
  add("Reset", MatrixAction::reset); add("Clear", MatrixAction::clear);
  auto* fill = menu.addAction(QStringLiteral("Fill…")); fill->setObjectName("NeighborhoodMatrixFill");
  connect(fill, &QAction::triggered, this, [this] {
    QDialog dialog(this); dialog.setWindowTitle("Fill Matrix"); auto* layout = new QVBoxLayout(&dialog);
    auto* value = numeric("Value", "fillValue", -10000, 10000, 1, .1); value->setValue(1); layout->addWidget(value);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog); layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    install_title_bar(dialog, {}, true);
    if (dialog.exec() == QDialog::Accepted) matrix_operation("Fill Matrix", MatrixAction::fill, value->value());
  });
  add("Normalize", MatrixAction::normalize); add("Invert Signs", MatrixAction::invert); menu.addSeparator();
  add("Rotate 90° CW", MatrixAction::clockwise); add("Rotate 90° CCW", MatrixAction::counterclockwise);
  add("Flip Horizontal", MatrixAction::horizontal); add("Flip Vertical", MatrixAction::vertical); menu.addSeparator();
  auto* save = menu.addAction(QStringLiteral("Save as Preset…")); save->setObjectName("NeighborhoodSavePreset");
  connect(save, &QAction::triggered, this, [this] { save_preset(); });
}

void NeighborhoodEffectControls::populate_presets() {
  preset_menu_->clear(); user_presets_ = load_neighborhood_presets();
  QMenu* category{}; std::string_view last;
  for (std::size_t i = 0; i < core::kNeighborhoodPresets.size(); ++i) {
    const auto& preset = core::kNeighborhoodPresets[i];
    if (last != preset.category) { category = preset_menu_->addMenu(QString::fromUtf8(preset.category)); last = preset.category; }
    auto* action = category->addAction(QString::fromUtf8(preset.name));
    action->setObjectName(QStringLiteral("NeighborhoodPreset%1").arg(i));
    connect(action, &QAction::triggered, this, [this, i] { apply(core::neighborhood_patch(core::neighborhood_preset(i)), "Apply Neighborhood Preset"); });
  }
  auto* user = preset_menu_->addMenu("User");
  if (user_presets_.empty()) user->addAction("No saved presets")->setEnabled(false);
  for (const auto& preset : user_presets_) {
    auto* action = user->addAction(preset.name);
    connect(action, &QAction::triggered, this, [this, preset] { apply(core::neighborhood_patch(preset.settings), "Apply Neighborhood Preset"); });
  }
  user->addSeparator(); auto* save = user->addAction(QStringLiteral("Save as Preset…"));
  connect(save, &QAction::triggered, this, [this] { save_preset(); });
}

void NeighborhoodEffectControls::save_preset() {
  if (gesture_) commit();
  const auto entries = targets(); if (entries.empty()) return;
  if (!std::ranges::all_of(entries, [&](const auto& entry) { return entry.settings == entries.front().settings; })) {
    failed_("Select matching Neighborhood Filter settings to save a preset"); return;
  }
  auto name = prompt_text(this, "Save Neighborhood Preset", "Name", {}, "Save").value_or(QString{}).trimmed();
  if (name.isEmpty()) return;
  if (name.size() > 80) { failed_("Preset names are limited to 80 characters"); return; }
  auto presets = load_neighborhood_presets();
  const auto found = std::ranges::find(presets, name, &NamedNeighborhoodPreset::name);
  if (found != presets.end()) found->settings = entries.front().settings;
  else if (presets.size() < 64) presets.push_back({name, entries.front().settings});
  else { failed_("The user preset library is full (64 presets)"); return; }
  if (!save_neighborhood_presets(presets)) { failed_("Could not save the Neighborhood preset library"); return; }
  user_presets_ = std::move(presets); refresh();
}

void NeighborhoodEffectControls::finish(const core::ActionResult& result) {
  refresh();
  if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}

bool NeighborhoodEffectControls::begin(const char* label) {
  return gesture_.begin_effects(label, [this]() -> const std::vector<Target>& { return gesture_start_ = targets(); });
}

bool NeighborhoodEffectControls::submit(const std::vector<core::EffectSelection>& selected, const Patch& patch) {
  core::EffectProperties properties; properties.neighborhood = patch;
  return gesture_.check(editor_.effects.set_effect_properties(selected, properties));
}

void NeighborhoodEffectControls::stream(const Patch& patch) {
  if (refreshing_ || !begin() || !submit(gesture_.effects(), patch)) return;
  refresh(); previewed_();
}

void NeighborhoodEffectControls::apply(const Patch& patch, const char* label) {
  if (refreshing_) return;
  if (gesture_) commit();
  if (begin(label) && submit(gesture_.effects(), patch)) commit();
}

void NeighborhoodEffectControls::commit() { gesture_.commit(); }

void NeighborhoodEffectControls::cancel() { gesture_.cancel(); }

void NeighborhoodEffectControls::refresh() {
  if (!active_ || !matrix_) return;
  const auto entries = targets(); if (entries.empty()) return;
  refreshing_ = true; shown_ = entries.front().settings;
  if (!gesture_) {
    for (auto& update : combo_refresh_) update(entries);
    for (const auto& number : numbers_) {
      const auto value = shown_.*number.member;
      const bool mixed = std::ranges::any_of(entries, [&](const auto& entry) { return entry.settings.*number.member != value; });
      set_numeric_mixed(*number.control, mixed, value);
    }
    const bool clamp_mixed = std::ranges::any_of(entries, [&](const auto& entry) { return entry.settings.clamp != shown_.clamp; });
    const QSignalBlocker blocker(clamp_); clamp_->setCheckState(clamp_mixed ? Qt::PartiallyChecked : shown_.clamp ? Qt::Checked : Qt::Unchecked);
  }
  matrix_->setSize(shown_.size);
  matrix_->setEnabled(!size_->property("vectoMixed").toBool() && !combine_->property("vectoMixed").toBool());
  cell_value_->setVisible(!mask_mode());
  bool first = true, mixed = false; double weight{};
  for (std::size_t i = 0; i < core::kNeighborhoodCells; ++i) {
    auto* cell = matrix_->cells[i]; cell->mask = mask_mode(); cell->selected = cell_selection_[i];
    cell->weight = shown_.weights[i]; cell->enabled_sample = shown_.enabled[i];
    cell->mixed = std::ranges::any_of(entries, [&](const auto& entry) {
      return mask_mode() ? entry.settings.enabled[i] != shown_.enabled[i] : entry.settings.weights[i] != shown_.weights[i];
    });
    cell->setProperty("vectoMixed", cell->mixed); cell->update();
    cell->setAccessibleDescription(cell->mixed ? "Mixed sample values" : mask_mode()
        ? (cell->enabled_sample ? "Enabled sample" : "Disabled sample") : QString::number(cell->weight));
    if (cell_selection_[i] && core::neighborhood_cell_visible(shown_.size, i)) {
      if (first) { weight = cell->weight; first = false; }
      mixed = mixed || cell->mixed || weight != cell->weight;
    }
  }
  if (!gesture_) {
    set_numeric_mixed(*cell_value_, mixed, weight);
    cell_value_->setDefaultValue(Settings{}.weights[anchor_]);
  }
  cell_value_->setEnabled(matrix_->isEnabled() && !first);
  const bool custom = shown_.normalize == core::NeighborhoodNormalize::custom && !normalize_->property("vectoMixed").toBool();
  divisor_->setVisible(custom); offset_->setVisible(custom);
  depth_->setVisible(!mask_mode());
  const bool difference = shown_.combine == core::NeighborhoodCombine::difference || shown_.combine == core::NeighborhoodCombine::absolute_difference;
  absolute_->setVisible(difference);
  { const QSignalBlocker blocker(absolute_);
    absolute_->setCheckState(combine_->property("vectoMixed").toBool() ? Qt::PartiallyChecked :
        shown_.combine == core::NeighborhoodCombine::absolute_difference ? Qt::Checked : Qt::Unchecked); }
  distance_->setFieldLabel(shown_.combine == core::NeighborhoodCombine::range ? "Radius" : "Distance");
  const auto tap_count = std::ranges::count_if(shown_.weights, [](double value) { return value != 0; });
  direction_buttons_->setVisible(!mask_mode() && tap_count == 1 && shown_.weights[40] == 0);
  QString preset = "Custom";
  const bool same = std::ranges::all_of(entries, [&](const auto& entry) { return entry.settings == shown_; });
  if (!same) preset = QString(QChar(0x2014));
  else {
    for (std::size_t i = 0; i < core::kNeighborhoodPresets.size(); ++i)
      if (core::neighborhood_preset(i) == shown_) preset = QString::fromUtf8(core::kNeighborhoodPresets[i].name);
    for (const auto& entry : user_presets_) if (entry.settings == shown_) preset = entry.name;
  }
  // Default mask cells outside the 3×3 are dormant, so initial Sharpen remains named.
  if (shown_ == Settings{}) preset = "Sharpen";
  presets_->setText(preset); bindings_.refresh(); refreshing_ = false;
}

void NeighborhoodEffectControls::select_cell(std::size_t cell, Qt::KeyboardModifiers modifiers) {
  if (modifiers.testFlag(Qt::ShiftModifier)) {
    cell_selection_.reset();
    const int x0 = std::min(int(cell % 9), int(anchor_ % 9)), x1 = std::max(int(cell % 9), int(anchor_ % 9));
    const int y0 = std::min(int(cell / 9), int(anchor_ / 9)), y1 = std::max(int(cell / 9), int(anchor_ / 9));
    for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) cell_selection_.set(std::size_t(y * 9 + x));
  } else if (modifiers.testFlag(Qt::ControlModifier) || modifiers.testFlag(Qt::MetaModifier)) cell_selection_.flip(cell);
  else if (!cell_selection_[cell]) { cell_selection_.reset(); cell_selection_.set(cell); }
  if (cell_selection_.none()) cell_selection_.set(cell);
  if (!modifiers.testFlag(Qt::ShiftModifier)) anchor_ = cell;
  refresh();
}

void NeighborhoodEffectControls::paint_cell(std::size_t cell) {
  if (painted_[cell]) return;
  painted_.set(cell);
  for (const auto& target : gesture_start_) {
    Patch patch;
    if (mask_mode()) patch.enabled[cell] = brush_mode_->currentIndex() == 2 ? false : brush_mode_->currentIndex() == 1 || brush_value_->value() != 0;
    else {
      const double value = brush_mode_->currentIndex() == 0 ? brush_value_->value() :
          target.settings.weights[cell] + (brush_mode_->currentIndex() == 1 ? 1 : -1) * brush_value_->value();
      patch.weights[cell] = std::clamp(value, -10000., 10000.);
    }
    if (!submit({target.selection}, patch)) return;
  }
  refresh(); previewed_();
}

bool NeighborhoodEffectControls::eventFilter(QObject* object, QEvent* event) {
  auto* cell = dynamic_cast<NeighborhoodMatrixCell*>(object);
  if (!cell || !matrix_->isEnabled()) return QWidget::eventFilter(object, event);
  const auto found = std::ranges::find(matrix_->cells, cell);
  const auto index = std::size_t(found - matrix_->cells.begin());
  if (event->type() == QEvent::KeyPress) {
    auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() == Qt::Key_Escape && painting_) { cancel(); return true; }
    if (key->matches(QKeySequence::SelectAll)) { cell_selection_.set(); refresh(); return true; }
    if (key->key() == Qt::Key_Space || key->key() == Qt::Key_Return || key->key() == Qt::Key_F2 ||
        (!key->text().isEmpty() && key->modifiers() == Qt::NoModifier)) {
      select_cell(index, key->modifiers());
      if (mask_mode()) { Patch p; p.enabled[index] = !shown_.enabled[index]; apply(p, "Toggle Neighborhood Sample"); }
      else { cell_value_->setFocus(Qt::ShortcutFocusReason);
        if (key->key() != Qt::Key_Return && key->key() != Qt::Key_Space) QApplication::sendEvent(cell_value_, key); }
      return true;
    }
  }
  if (event->type() == QEvent::MouseButtonPress) {
    const auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() != Qt::LeftButton || mouse->modifiers() == Qt::AltModifier) return false;
    if (gesture_) commit();
    if (brush_->isChecked()) {
      cell->setFocus();  // Finish the numeric editor before opening the stroke.
      if (!begin("Paint Neighborhood Matrix")) return true;
      painting_ = true; painted_.reset(); paint_position_ = mouse->globalPosition().toPoint();
      cell->grabMouse(); paint_cell(index); return true;
    }
    select_cell(index, mouse->modifiers());
    if (mouse->modifiers() != Qt::NoModifier) return true;
    if (mask_mode()) {
      Patch p; for (std::size_t i = 0; i < core::kNeighborhoodCells; ++i)
        if (cell_selection_[i] && core::neighborhood_cell_visible(shown_.size, i)) p.enabled[i] = !shown_.enabled[index];
      apply(p, "Toggle Neighborhood Samples"); return true;
    }
  } else if (event->type() == QEvent::MouseMove && painting_) {
    const auto end = static_cast<QMouseEvent*>(event)->globalPosition().toPoint();
    const auto delta = end - paint_position_; const int steps = std::max(1, delta.manhattanLength() / 8);
    for (int i = 1; i <= steps && painting_; ++i)
      if (const auto next = matrix_->cellAt(paint_position_ + delta * i / steps)) paint_cell(*next);
    paint_position_ = end; return true;
  } else if (event->type() == QEvent::MouseButtonRelease) {
    if (painting_) { commit(); return true; }
    const auto* mouse = static_cast<QMouseEvent*>(event);
    if (mask_mode() || mouse->modifiers() != Qt::NoModifier) return true;
  }
  return QWidget::eventFilter(object, event);
}

}  // namespace vecto::ui::windows
