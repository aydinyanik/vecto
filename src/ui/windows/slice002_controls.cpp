#include "inspector_refresh.hpp"
#include "slice002_controls.hpp"
#include "collapsible_attribute_section.hpp"
#include "idle_prebuilder.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/text_commands.hpp"
#include "vecto/core/reference_commands.hpp"
#include "file_browser_dialog.hpp"
#include "qr_payload_field.hpp"

#include <cmath>

namespace vecto::ui::windows {

core::FontFaceInfo Slice002Controls::portable_face_info(const QString& family, const QString& style, const QFont& font) {
  const auto weight = static_cast<std::uint16_t>(std::clamp(static_cast<int>(font.weight()), 1, 1000));
  const auto stretch = static_cast<std::uint16_t>(font.stretch() > 0 ? std::clamp(font.stretch(), 1, 1000) : 100);
  const auto identity = family + QChar(0x1f) + style + QChar(0x1f) + QString::number(weight) + QChar(0x1f) + QString::number(stretch);
  return {family.toStdString(), style.toStdString(), weight, stretch, static_cast<std::uint64_t>(qHash(identity))};
}

Slice002Controls::Slice002Controls(core::EditorServices& editor, bool compact, std::function<void()> changed,
    std::function<void()> preview_changed, std::function<void(QString)> failed, QWidget* parent)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)),
      preview_changed_(std::move(preview_changed)), failed_(std::move(failed)) {
  family_ = new TypographyFamilyButton(false, this); family_->setObjectName(QStringLiteral("fontFamily"));
  family_->setAccessibleName(QStringLiteral("Font family")); family_->setToolTip(QStringLiteral("Choose font family"));
  popup_ = new FontFamilyPopup(this);
  popup_->describe_weights = [this](const QString& family) {
    return typography_weight_description(typography_font_options(editor_,family,style_->currentData().toString()));
  };
  popup_->has_variable_weights = [this](const QString& family) {
    const auto font = typography_requested_font(family,style_->currentData().toString());
    return typography_variable_weight_axis(font.fontTable("fvar")).has_value();
  };
  weight_ = new TypographyWeightControl(this); connect_number(weight_, core::kTextFontWeight);
  style_ = new TypographyComboBox({}, this); style_->setObjectName(QStringLiteral("fontStyle"));
  style_->setAccessibleName(QStringLiteral("Font style"));
  style_->addItem(QStringLiteral("Normal"), QStringLiteral("Regular"));
  style_->addItem(QStringLiteral("Italic"), QStringLiteral("Italic"));
  style_->addItem(QStringLiteral("Oblique"), QStringLiteral("Oblique"));
  style_->setToolTip(QStringLiteral("Font style · animated with stepped keys. For a smooth lean, use Character → Slant."));
  style_->setPlaceholderText(QStringLiteral("—"));
  size_ = spin(*core::text_typography_property(core::kTextSize));
  auto* alignment = new QWidget(this); alignment->setObjectName(QStringLiteral("textAlignment"));
  auto* align_row = new QHBoxLayout(alignment); align_row->setContentsMargins(0,0,0,0);
  align_row->setSpacing(compact ? 1 : 0); align_row->setAlignment(Qt::AlignLeft);
  alignment->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  const std::array<std::u16string_view,3> icons{u"text-align-left", u"text-align-center", u"text-align-right"};
  const std::array<QString,3> labels{QStringLiteral("Left"), QStringLiteral("Center"), QStringLiteral("Right")};
  for (int i = 0; i < 3; ++i) {
    auto* button = new QToolButton(alignment); alignment_[i] = button;
    button->setCheckable(true); button->setFixedSize(30,34);
    button->setIcon(ui_icon(icons[i], {18,18}, "#D6D7D2", devicePixelRatioF()));
    button->setAccessibleName(QStringLiteral("Align text %1").arg(labels[i].toLower()));
    button->setToolTip(labels[i] + QStringLiteral(" · also sets the final paragraph line when justified"));
    button->setObjectName(QStringLiteral("textAlign%1").arg(labels[i]));
    align_row->addWidget(button); bind(button, core::kTextAlignment);
    connect(button, &QToolButton::clicked, this, [this,i] { apply({{std::string(core::kTextAlignment), static_cast<core::TextAlignment>(i)}}, "Text alignment"); });
    bind_property_reset(button, [this] { apply({{std::string(core::kTextAlignment), core::TextAlignment::start}}, "Reset text alignment"); });
  }
  justify_ = new QToolButton(alignment); justify_->setCheckable(true); justify_->setFixedSize(30,34);
  justify_->setIcon(ui_icon(u"text-justify", {18,18}, "#D6D7D2", devicePixelRatioF()));
  justify_->setObjectName(QStringLiteral("text.justify")); justify_->setAccessibleName(QStringLiteral("Justify text"));
  justify_->setToolTip(QStringLiteral("Fill wrapped lines across the text frame. The final line follows Left, Center, or Right. Point text has no wrapping width."));
  if (compact) align_row->addSpacing(5);
  align_row->addWidget(justify_); bind(justify_, "text.justify");
  connect(justify_, &QToolButton::clicked, this, [this](bool checked) { apply({{"text.justify", checked}}, "Justify text"); });
  bind_property_reset(justify_, [this] { apply({{"text.justify", false}}, "Reset justification"); });
  auto* column = new QVBoxLayout(this); column->setContentsMargins(0,0,0,0); column->setSpacing(6);
  if (compact) {
    auto* scroll = new QScrollArea(this); scroll->setFrameShape(QFrame::NoFrame); scroll->setWidgetResizable(true);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff); scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    auto* contents = new QWidget(scroll); auto* row = new QHBoxLayout(contents);
    row->setContentsMargins(0,0,0,0); row->setSpacing(5); row->setSizeConstraint(QLayout::SetMinimumSize);
    family_->setFixedWidth(170); size_->setFixedWidth(112); weight_->setFixedWidth(124); style_->setFixedWidth(94);
    for (auto* control : std::array<QWidget*,4>{family_,size_,weight_,style_}) { control->setFixedHeight(34); row->addWidget(control); }
    row->addWidget(alignment);
    add_flyout(*row, core::TextTypographyGroup::character, QStringLiteral("Character"));
    add_flyout(*row, core::TextTypographyGroup::spacing, QStringLiteral("Spacing"));
    add_flyout(*row, core::TextTypographyGroup::paragraph, QStringLiteral("Paragraph"));
    row->addWidget(make_character_selection_control(editor_, changed_, failed_, this));
    row->addStretch(); scroll->setWidget(contents); column->addWidget(scroll);
  } else {
    column->setSpacing(4); column->setAlignment(Qt::AlignTop); column->setSizeConstraint(QLayout::SetMinimumSize);
    column->addWidget(new AttributeGroupTitle(QStringLiteral("Text"), this));
    column->addWidget(content_field());
    column->addWidget(new AttributeGroupTitle(QStringLiteral("Font"), this));
    family_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    column->addWidget(labeled(QStringLiteral("Family"), family_));
    auto* width = option(*core::text_typography_property(core::kTextFontStretch));
    column->addWidget(size_); column->addWidget(width); pair_property_rows(column, size_, width);
    auto* weight = labeled(QStringLiteral("Weight"), weight_);
    auto* style = labeled(QStringLiteral("Style"), style_);
    column->addWidget(weight); column->addWidget(style); pair_property_rows(column, weight, style);
    font_path_ = new ReferencePathField(this); column->addWidget(font_path_);
    for (auto* label : font_path_->findChildren<QLabel*>())
      if (label->buddy()) label->setText(QStringLiteral("Font file"));
    font_path_->setToolTip("Document-local font file for selected text references. System fonts can be bound to a file here.");
    font_path_->commit = [this](const QString& path) { if (relink_font_files) relink_font_files(font_file_uses(), path); };
    font_path_->browse = [this] {
      const auto file = run_file_browser(this, {.mode = FileBrowserMode::open, .title = "Link font file", .filters = "Fonts (*.ttf *.otf *.ttc);;All files (*)"});
      if (!file.isEmpty() && relink_font_files) relink_font_files(font_file_uses(), file);
    };
    auto* actions = new QHBoxLayout; actions->setContentsMargins(0,0,0,0); actions->setSpacing(6);
    actions->addWidget(alignment);
    actions->addWidget(make_character_selection_control(editor_, changed_, failed_, this));
    actions->addStretch(); column->addLayout(actions);
    for (auto group : {core::TextTypographyGroup::character, core::TextTypographyGroup::spacing, core::TextTypographyGroup::paragraph}) {
      auto* heading = new AttributeGroupTitle(group == core::TextTypographyGroup::character ? "Character" : group == core::TextTypographyGroup::spacing ? "Spacing" : "Paragraph", this);
      column->addWidget(heading); add_options(*column, group, true);
      if (group == core::TextTypographyGroup::character) column->addWidget(draw_order_row());
    }
    auto* advanced = new CollapsibleAttributeSection(QStringLiteral("Advanced Typography"), [this](QWidget* parent) {
      auto* content = new QWidget(parent);
      auto* fields = new QVBoxLayout(content); fields->setContentsMargins(0,0,0,0); fields->setSpacing(4);
      add_options(*fields, core::TextTypographyGroup::advanced, true);
      return content;
    }, this);
    advanced->setObjectName(QStringLiteral("textAdvancedTypography")); advanced->setDefaultExpanded(false);
    column->addWidget(advanced);
    column->addStretch();
  }
  bind(family_, core::kTextFontFamily); bind(style_, core::kTextFontStyle);
  bind_property_reset(family_, [this] { apply({{std::string(core::kTextFontFamily), core::FontRequest{}.family}}, "Reset font family"); });
  bind_property_reset(style_, [this] { apply({{std::string(core::kTextFontStyle), core::FontRequest{}.style}}, "Reset font style"); });
  connect(family_, &QToolButton::clicked, this, [this] { open_picker(); }); family_->installEventFilter(this);
  popup_->preview = [this](const QString& family) { stream(core::kTextFontFamily, family.toStdString(), true); };
  popup_->cancel = [this] { if (font_preview_active_) finish_preview(false); };
  popup_->commit = [this](const QString& family) { return stream(core::kTextFontFamily, family.toStdString(), true) && finish_preview(true); };
  style_->begin = [this] { if (preview_owned_) finish_preview(true); return !editor_.session.transaction_active(); };
  style_->preview = [this](int i) { if (i >= 0) stream(core::kTextFontStyle, style_->itemData(i).toString().toStdString(), true); };
  style_->cancel = [this] { finish_preview(false); };
  style_->dismissed = [this] { refresh(); };
  connect(style_, &QComboBox::activated, this, [this](int i) {
    if (i < 0 || updating_) return;
    if (stream(core::kTextFontStyle, style_->itemData(i).toString().toStdString(), true)) finish_preview(true);
  });
  if (std::ranges::all_of(editor_.text.fonts(), bundled_fallback)) discover_fonts();
  connect(qApp, &QGuiApplication::fontDatabaseChanged, this, [this] {
    font_options_key_.clear(); refresh();
  }, Qt::QueuedConnection);
  restore_text_creation_font(editor_); refresh();
}

void Slice002Controls::refresh() {
  refresh_font_path();
  constexpr std::array<std::string_view, 1> prefixes{"text."};
  const auto properties = editor_.properties.common_properties({}, prefixes);
  const auto find = [&](std::string_view id) { return std::ranges::find(properties, id, &core::PropertyDescriptor::id); };
  updating_ = true;
  const auto family = find(core::kTextFontFamily), style = find(core::kTextFontStyle);
  const bool eligible = family != properties.end();
  current_family_ = eligible && family->common_value ? QString::fromStdString(std::get<std::string>(*family->common_value)) : QString{};
  const auto current_style = style != properties.end() && style->common_value ? QString::fromStdString(std::get<std::string>(*style->common_value)) : QString{};
  family_->setEnabled(eligible); style_->setEnabled(eligible);
  family_->setText(current_family_.isEmpty() ? QStringLiteral("—") : current_family_);
  QFont specimen = font(); if (!current_family_.isEmpty()) specimen.setFamily(current_family_); family_->setFont(specimen);
  if (!style_->preview_open()) { const QSignalBlocker block(style_); style_->setCurrentIndex(current_style.isEmpty() ? -1 : slant_of(current_style)); }
  const auto options_key = current_family_ + QChar(0x1f) + QString::number(slant_of(current_style)) + QString::number(editor_.text.fonts().size());
  if (options_key != font_options_key_) {
    font_options_key_ = options_key;
    const QSignalBlocker block(weight_); weight_->setFontOptions(typography_font_options(editor_, current_family_, current_style));
  }
  family_->setToolTip(current_family_.isEmpty() ? QStringLiteral("Choose font family") :
      current_family_ + QStringLiteral("\n") + typography_weight_description(weight_->fontOptions()));
  for (const auto& refresh : refresh_fields_) refresh(properties);
  const auto side = find(core::kTextAlignment), justified = find("text.justify");
  for (int i = 0; i < 3; ++i) {
    const QSignalBlocker block(alignment_[i]); alignment_[i]->setEnabled(side != properties.end());
    alignment_[i]->setChecked(side != properties.end() && side->common_value && static_cast<int>(std::get<core::TextAlignment>(*side->common_value)) == i);
    alignment_[i]->setProperty("vectoMixed", side != properties.end() && side->mixed);
  }
  justify_->setEnabled(justified != properties.end());
  justify_->setChecked(justified != properties.end() && justified->common_value && std::get<bool>(*justified->common_value));
  justify_->setProperty("vectoMixed", justified != properties.end() && justified->mixed);
  refresh_features(); bindings_.refresh(); updating_ = false;
}

std::vector<core::ReferenceUse> Slice002Controls::font_file_uses() const {
  std::vector<core::ReferenceUse> result;
  for (const auto& row : core::external_references(editor_.session.document())) if (row.kind == core::ReferenceKind::font)
    for (const auto& use : row.uses) if (std::ranges::find(editor_.session.inspected_selection().ordered, use.owner) != editor_.session.inspected_selection().ordered.end()) result.push_back(use);
  return result;
}
void Slice002Controls::refresh_font_path() {
  if (!font_path_) return;
  QString stored, resolved, binding; bool mixed{}, first{true};
  for (const auto& row : core::external_references(editor_.session.document())) if (row.kind == core::ReferenceKind::font)
    for (const auto& use : row.uses) if (std::ranges::find(editor_.session.inspected_selection().ordered, use.owner) != editor_.session.inspected_selection().ordered.end()) {
      const auto path = QString::fromStdString(core::stored_reference_path(row.locator, row.relative_path, editor_.references.document_path()));
      if (first) { stored = path; resolved = QString::fromStdString(row.locator); first = false; } else mixed |= stored != path;
      binding += QString::fromStdString(use.owner.text() + use.slot + use.font_style) + '\n';
    }
  font_path_->setEnabled(!first); font_path_->value(stored, resolved, mixed, binding);
}

void Slice002Controls::hideEvent(QHideEvent* event) {
  popup_->hide(); weight_->dismiss(); if (style_->preview_open()) style_->hidePopup();
  for (auto* menu : flyouts_) menu->hide();
  QWidget::hideEvent(event);
}

bool Slice002Controls::eventFilter(QObject* watched, QEvent* event) {
  if (watched == family_ && event->type() == QEvent::KeyPress) {
    const int key = static_cast<QKeyEvent*>(event)->key();
    if (key == Qt::Key_Down || key == Qt::Key_Up || key == Qt::Key_Return || key == Qt::Key_Enter) { open_picker(); return true; }
  }
  return QWidget::eventFilter(watched, event);
}

int Slice002Controls::slant_of(const QString& style) {
  if (style.contains("Italic", Qt::CaseInsensitive)) return 1;
  if (style.contains("Oblique", Qt::CaseInsensitive)) return 2;
  return 0;
}

bool Slice002Controls::bundled_fallback(const core::FontFaceInfo& face) {
  return (face.fingerprint == 1 && face.family == "Noto Sans") || (face.fingerprint == 2 && face.family == "Noto Sans Arabic");
}

void Slice002Controls::bind(QWidget* field, std::string_view property) {
  const auto id = std::string(property);
  auto* key = bindings_.leading(editor_, field, {.animatable=true, .addresses=[this,id] { return core::text_typography_addresses(editor_,id); }, .property=id}, changed_, failed_, this);
  if (key) key->hide();
}

// Paint order of the characters: an object setting, not ranged typography. Order Seed
// shuffles Random and shows only for it.
QWidget* Slice002Controls::draw_order_row() {
  const auto id = std::string(core::kTextDrawOrder);
  auto* combo = new QComboBox(this); combo->setPlaceholderText(QStringLiteral("—"));
  combo->setObjectName(QString::fromStdString(id)); combo->setAccessibleName(QStringLiteral("Draw Order"));
  for (std::size_t i = 0; i < core::kGeneratedDrawOrders.size(); ++i)
    combo->addItem(QString::fromUtf8(core::kGeneratedDrawOrderLabels[i]), QString::fromUtf8(core::kGeneratedDrawOrders[i]));
  connect(combo, &QComboBox::activated, this, [this,id,combo](int i) {
    if (!updating_ && i >= 0) apply({{id,combo->itemData(i).toString().toStdString()}}, "Text draw order");
  });
  refresh_fields_.push_back([combo,id](const Properties& values) {
    const auto value = std::ranges::find(values, id, &core::PropertyDescriptor::id); const QSignalBlocker block(combo);
    combo->setEnabled(value != values.end());
    combo->setCurrentIndex(value != values.end() && !value->mixed && value->common_value
        ? combo->findData(QString::fromStdString(std::get<std::string>(*value->common_value))) : -1);
  });
  auto* key = bindings_.leading(editor_, combo, {.animatable=true, .addresses=[this,id] {
    std::vector<core::AnimationPropertyAddress> result;
    for (const auto& owner : editor_.properties.animation_property_targets(id)) result.push_back({owner, id});
    return result;
  }, .property=id}, changed_, failed_, this);
  if (key) key->hide();
  bind_property_reset(combo, [this,id] {
    apply({{id, std::string(core::generated_draw_order_name(core::GeneratedDrawOrder::automatic))}}, "Reset text draw order");
  });
  const auto seed_id = std::string(core::kTextDrawOrderSeed);
  auto* seed = new ui::ScrubbableDoubleSpinBox(this); seed->setFieldLabel(QStringLiteral("Order Seed"));
  seed->setObjectName(QString::fromStdString(seed_id)); seed->setAccessibleName(seed->fieldLabel());
  seed->setRange(0.0, double(core::kGeneratedDrawOrderSeedMaximum)); seed->setDecimals(0); seed->setSingleStep(1.0);
  seed->setDefaultValue(0.0);
  seed->setEditingCanceledCallback([this] { finish_preview(false); });
  connect(seed, &QDoubleSpinBox::editingFinished, this, [this] { finish_preview(true); });
  connect(seed, &QDoubleSpinBox::valueChanged, this, [this,seed_id](double number) { stream(seed_id, std::round(number), false); });
  refresh_fields_.push_back([seed,id,seed_id](const Properties& values) {
    const auto order = std::ranges::find(values, id, &core::PropertyDescriptor::id);
    const auto value = std::ranges::find(values, seed_id, &core::PropertyDescriptor::id);
    seed->setVisible(order != values.end() && !order->mixed && order->common_value &&
        std::get<std::string>(*order->common_value) == core::generated_draw_order_name(core::GeneratedDrawOrder::random));
    seed->setEnabled(value != values.end());
    std::optional<double> number;
    if (value != values.end() && value->common_value) number = std::get<double>(*value->common_value);
    set_numeric_mixed(*seed, value != values.end() && value->mixed, number);
  });
  auto* seed_key = bindings_.leading(editor_, seed, {.animatable=true, .addresses=[this,seed_id] {
    std::vector<core::AnimationPropertyAddress> result;
    for (const auto& owner : editor_.properties.animation_property_targets(seed_id)) result.push_back({owner, seed_id});
    return result;
  }, .property=seed_id}, changed_, failed_, this);
  if (seed_key) seed_key->hide();
  auto* rows = new QWidget(this); auto* layout = new QVBoxLayout(rows); layout->setContentsMargins(0,0,0,0); layout->setSpacing(4);
  layout->addWidget(labeled(QStringLiteral("Draw Order"), combo)); layout->addWidget(seed);
  return rows;
}

// The whole text of the selected Text objects (text.content), keyed with stepped
// keys. Enter adds a line; Ctrl+Enter or leaving the field commits one undo step;
// Escape restores the shown value. Several selected objects get the same text.
QWidget* Slice002Controls::content_field() {
  const auto id = std::string(core::kTextContent);
  auto* field = new QrPayloadField<QPlainTextEdit>(this);
  field->setObjectName(QString::fromStdString(id));
  field->setAccessibleName(QStringLiteral("Text"));
  field->setFixedHeight(82);
  field->setTabChangesFocus(true);
  field->submitted = [this, id](std::string value) {
    apply({{id, std::move(value)}}, "Edit Text");
  };
  refresh_fields_.push_back([this, field, id](const Properties& values) {
    const auto value = std::ranges::find(values, id, &core::PropertyDescriptor::id);
    const bool present = value != values.end();
    field->setEnabled(present);
    QString shown;
    if (present && !value->mixed && value->common_value) {
      if (const auto* content = std::get_if<std::string>(&*value->common_value)) {
        shown = QString::fromStdString(*content);
      }
    }
    field->refresh(shown, present && value->mixed,
                   InspectorRefresh::preserve_pending_input(field, editor_));
  });
  auto* key = bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, id] {
    std::vector<core::AnimationPropertyAddress> result;
    for (const auto& owner : editor_.properties.animation_property_targets(id)) {
      result.push_back({owner, id});
    }
    return result;
  }, .property = id}, changed_, failed_, this);
  if (key) {
    key->setBeforeCommand([field] { field->commit(); });
    key->hide();
  }
  bind_property_default(field, std::string{}, [this, id](const std::string& value) {
    apply({{id, value}}, "Reset Text");
  });
  return field;
}

QWidget* Slice002Controls::labeled(QString label, QWidget* field) {
  auto* row = new QWidget(this); auto* layout = new QHBoxLayout(row); layout->setContentsMargins(0,0,0,0); layout->setSpacing(6);
  auto* caption = new QLabel(std::move(label), row); caption->setBuddy(field); layout->addWidget(caption); layout->addWidget(field, 1); return row;
}

void Slice002Controls::connect_number(ui::ScrubbableDoubleSpinBox* field, std::string_view property) {
  const auto id = std::string(property); bind(field, property);
  field->setEditingCanceledCallback([this] { finish_preview(false); });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { finish_preview(true); });
  connect(field, &QDoubleSpinBox::valueChanged, this, [this,field,id](double number) {
    if (updating_) return;
    if (field == weight_) {
      number = weight_->authoredValue(number); const QSignalBlocker block(field); field->setValue(number);
    }
    stream(id, number, id.starts_with("text.font."));
  });
  refresh_fields_.push_back([field,id,this](const Properties& values) {
    const auto value = std::ranges::find(values, id, &core::PropertyDescriptor::id);
    field->setEnabled(value != values.end());
    std::optional<double> number;
    if (value != values.end() && value->common_value) number = std::get<double>(*value->common_value);
    if (field == weight_ && number) {
      const auto& options = weight_->fontOptions(); const QSignalBlocker block(field);
      field->setRange(std::min(options.minimum,*number), std::max(options.maximum,*number));
    }
    set_numeric_mixed(*field, value != values.end() && value->mixed, number);
  });
}

ui::ScrubbableDoubleSpinBox* Slice002Controls::spin(const core::TextTypographyProperty& spec) {
  auto* field = new ui::ScrubbableDoubleSpinBox(this); field->setFieldLabel(QString::fromUtf8(spec.label.data(), spec.label.size()));
  field->setObjectName(QString::fromUtf8(spec.id.data(), spec.id.size())); field->setAccessibleName(field->fieldLabel());
  field->setRange(spec.minimum, spec.maximum); field->setDecimals(2); field->setSingleStep(spec.step);
  field->setDefaultValue(std::get<double>(spec.initial)); connect_number(field, spec.id); return field;
}

bool Slice002Controls::stream(std::string_view id, core::PropertyValue value, bool font) {
  if (updating_ || !begin_preview(font)) return false;
  const auto result = editor_.properties.stream_properties({{std::string(id), std::move(value)}});
  if (!result.ok) { finish_preview(false); failed_(QString::fromStdString(result.message)); return false; }
  preview_changed_(); return true;
}

void Slice002Controls::apply(std::vector<core::PropertyEdit> edits, const std::string& label) {
  if (updating_) return;
  if (preview_owned_) finish_preview(true);
  const auto result = editor_.properties.set_properties(edits, label);
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else { if (std::ranges::any_of(edits, [](const auto& edit) { return edit.id.starts_with("text.font."); })) remember_text_creation_font(editor_); changed_(); }
}

bool Slice002Controls::finish_preview(bool commit) {
  if (!preview_owned_) return false;
  const bool remember = commit && font_preview_active_;
  preview_owned_ = false; font_preview_active_ = false;
  if (!editor_.session.transaction_active()) return false;
  const auto result = commit ? editor_.session.commit_transaction() : editor_.session.cancel_transaction();
  if (result.ok && remember) remember_text_creation_font(editor_);
  if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
  return result.ok;
}

bool Slice002Controls::begin_preview(bool font) {
  if (preview_owned_) { font_preview_active_ |= font; return true; }
  if (editor_.session.transaction_active() || !editor_.session.begin_transaction("Typography Preview").ok) return false;
  preview_owned_ = true; font_preview_active_ = font; return true;
}

void Slice002Controls::open_picker() {
  if (popup_->isVisible()) { popup_->hide(); return; }
  if (preview_owned_) finish_preview(true);
  if (editor_.session.transaction_active()) return;
  QStringList families; QSet<QString> used;
  for (const auto& face : editor_.text.fonts()) if (!bundled_fallback(face)) families.append(QString::fromStdString(face.family));
  for (const auto& text : editor_.session.document().texts()) {
    used.insert(QString::fromStdString(text.font.family));
    for (const auto& span : text.spans) if (span.style.font && span.style.font->family) used.insert(QString::fromStdString(*span.style.font->family));
  }
  popup_->open(*family_, std::move(families), std::move(used), current_family_);
}

void Slice002Controls::discover_fonts() {
  editor_.text.begin_font_refresh(); std::vector<core::FontFaceInfo> faces;
  for (const auto& family : QFontDatabase::families()) for (const auto& style : QFontDatabase::styles(family))
    faces.push_back(portable_face_info(family, style, QFontDatabase::font(family,style,12)));
  if (faces.empty()) editor_.text.fail_font_refresh("installed-font discovery returned no faces"); else editor_.text.finish_font_refresh(std::move(faces));
}

QString Slice002Controls::choice_label(const QString& value) {
  static const QMap<QString,QString> names{{"original","Original"},{"title-case","Title Case"},
    {"small-caps","Small Caps"},{"all-small-caps","All Small Caps"},{"old-style","Old-style"},
    {"auto","Automatic"},{"ltr","Left to right"},{"rtl","Right to left"},
    {"metrics","Font metrics"},{"off","Off"},{"manual","Manual pair adjustment"}};
  if (names.contains(value)) return names.value(value);
  auto label = value; label.replace('-', ' '); if (!label.isEmpty()) label[0] = label[0].toUpper(); return label;
}

QWidget* Slice002Controls::option(const core::TextTypographyProperty& spec) {
  if (std::holds_alternative<double>(spec.initial)) {
    auto* field = spin(spec);
    if (spec.id == "text.slant") field->setToolTip(QStringLiteral("Geometric slant in degrees · continuously shears the existing glyph outlines, independently of font Style."));
    if (spec.id == core::kTextFontStretch) {
      field->setDecimals(0);
      field->setSuffix(QStringLiteral("%"));
      field->setToolTip(QStringLiteral("Font width · 100% is the font's normal width. Lower values condense; higher values widen. Uses native width variants when available, with horizontal scaling for other fonts."));
    }
    if (spec.id == "text.kerning_adjustment") field->setToolTip(QStringLiteral("Manual pair spacing · choose Manual kerning. At a text caret, adjusts the preceding character; a selection adjusts each selected pair."));
    return field;
  }
  const auto id = std::string(spec.id);
  const auto label = QString::fromUtf8(spec.label.data(), spec.label.size());
  QWidget* field{}; QWidget* row{};
  if (std::holds_alternative<bool>(spec.initial)) {
    auto* check = new MixedStateCheckBox(label, this, std::get<bool>(spec.initial)); field = row = check;
    connect(check, &QCheckBox::checkStateChanged, this, [this,id,label](Qt::CheckState state) {
      if (!updating_ && state != Qt::PartiallyChecked) apply({{id, state == Qt::Checked}}, label.toStdString());
    });
    refresh_fields_.push_back([check,id](const Properties& values) {
      const auto value = std::ranges::find(values, id, &core::PropertyDescriptor::id); const QSignalBlocker block(check);
      check->setEnabled(value != values.end()); check->setCheckState(value != values.end() && value->mixed ? Qt::PartiallyChecked :
          value != values.end() && value->common_value && std::get<bool>(*value->common_value) ? Qt::Checked : Qt::Unchecked);
    });
  } else if (!spec.choices.empty()) {
    auto* combo = new QComboBox(this); field = combo; combo->setPlaceholderText(QStringLiteral("—"));
    for (const auto& choice : QString::fromUtf8(spec.choices.data(), spec.choices.size()).split('|')) combo->addItem(choice_label(choice), choice);
    connect(combo, &QComboBox::activated, this, [this,id,combo,label](int i) {
      if (!updating_ && i >= 0) apply({{id,combo->itemData(i).toString().toStdString()}}, label.toStdString());
    });
    refresh_fields_.push_back([combo,id](const Properties& values) {
      const auto value = std::ranges::find(values, id, &core::PropertyDescriptor::id); const QSignalBlocker block(combo);
      combo->setEnabled(value != values.end());
      combo->setCurrentIndex(value != values.end() && value->common_value ? combo->findData(QString::fromStdString(std::get<std::string>(*value->common_value))) : -1);
    });
    row = labeled(label, combo);
  } else {
    auto* line = new QLineEdit(this); field = line; row = labeled(label, line);
    line->setPlaceholderText(spec.id == "text.tab_stops" ? QStringLiteral("e.g. 96, 192, 320") : QStringLiteral("e.g. 1, 3"));
    connect(line, &QLineEdit::editingFinished, this, [this,id,line,label] {
      if (!updating_ && line->isModified()) { line->setModified(false); apply({{id,line->text().toStdString()}}, label.toStdString()); }
    });
    refresh_fields_.push_back([this,line,id](const Properties& values) {
      if (InspectorRefresh::preserve_pending_input(line, editor_)) return;
      const auto value = std::ranges::find(values, id, &core::PropertyDescriptor::id); const QSignalBlocker block(line);
      line->setEnabled(value != values.end()); line->setProperty("vectoMixed", value != values.end() && value->mixed);
      line->setText(value != values.end() && value->common_value ? QString::fromStdString(std::get<std::string>(*value->common_value)) : QString{});
    });
  }
  field->setObjectName(QString::fromStdString(id)); field->setAccessibleName(label); bind(field, id);
  bind_property_reset(field, [this,id,initial=spec.initial] {
    std::visit([&](const auto& value) { apply({{id,value}}, "Reset typography"); }, initial);
  });
  if (spec.id == "text.caps" || spec.id == "text.script") field->setToolTip(QStringLiteral("Uses font-designed glyphs when available; otherwise uses synthesized scaling and positioning. The source text is preserved."));
  if (spec.group == core::TextTypographyGroup::advanced) feature_fields_.emplace_back(field,id);
  return row;
}

QGroupBox* Slice002Controls::advanced_options() {
  auto* panel = new QGroupBox(QStringLiteral("Advanced"), this);
  panel->setObjectName(QStringLiteral("textAdvancedGroup"));
  auto* fields = new QVBoxLayout(panel); fields->setContentsMargins(10,10,10,10); fields->setSpacing(5);
  for (const auto& spec : core::text_typography_properties()) if (spec.group == core::TextTypographyGroup::advanced) fields->addWidget(option(spec));
  auto* hint = new QLabel(QStringLiteral("Availability follows the selected font. Unsupported options are disabled."), panel);
  hint->setWordWrap(true); fields->addWidget(hint); return panel;
}

void Slice002Controls::add_options(QVBoxLayout& layout, core::TextTypographyGroup group, bool inspector) {
  std::vector<std::pair<std::string_view, QWidget*>> rows;
  for (const auto& spec : core::text_typography_properties()) {
    if (spec.group != group || (inspector && spec.id == core::kTextFontStretch)) continue;
    auto* row = option(spec); layout.addWidget(row);
    if (inspector) rows.emplace_back(spec.id, row);
  }
  if (!inspector) return;
  const auto pair = [&](std::string_view first, std::string_view second) {
    const auto find = [&](std::string_view id) -> QWidget* {
      for (const auto& [property, row] : rows) if (property == id) return row;
      return nullptr;
    };
    if (auto* a = find(first)) if (auto* b = find(second)) pair_property_rows(&layout, a, b);
  };
  using Group = core::TextTypographyGroup;
  switch (group) {
    case Group::character:
      pair("text.caps", "text.script"); pair("text.underline", "text.strikethrough"); break;
    case Group::spacing:
      pair("text.kerning", "text.kerning_adjustment"); pair(core::kTextTracking, "text.word_spacing");
      pair(core::kTextLeading, "text.baseline_shift"); pair("text.scale_x", "text.scale_y"); break;
    case Group::paragraph:
      pair("text.paragraph_before", "text.paragraph_after"); pair("text.indent_left", "text.indent_right"); break;
    case Group::advanced:
      pair("text.figure_style", "text.figure_width"); pair("text.fractions", "text.slashed_zero"); break;
    case Group::toolbar: break;
  }
}

void Slice002Controls::add_flyout(QHBoxLayout& layout, core::TextTypographyGroup group, QString label) {
  auto* button = new MenuButton(this); button->setText(label); button->setAccessibleName(label + QStringLiteral(" typography settings"));
  button->setObjectName(QStringLiteral("text%1Flyout").arg(label)); button->setFixedHeight(34);
  button->setPopupMode(QToolButton::InstantPopup);
  auto* menu = new QMenu(button); flyouts_.push_back(menu);
  auto* panel = new QWidget(menu); auto* row = new QHBoxLayout(panel);
  row->setContentsMargins(10,10,10,10); row->setSpacing(12); row->setSizeConstraint(QLayout::SetFixedSize);
  // The flyout's fields are built on first open or in idle time.
  const auto build = [this,panel,row,group] {
    if (row->count()) return;
    auto* main = new QWidget(panel); main->setFixedWidth(334);
    auto* column = new QVBoxLayout(main); column->setContentsMargins(0,0,0,0); column->setSpacing(6);
    add_options(*column, group, false); row->addWidget(main,0,Qt::AlignTop);
    if (group == core::TextTypographyGroup::character) {
      auto* advanced = advanced_options(); advanced->setFixedWidth(354); row->addWidget(advanced,0,Qt::AlignTop);
    }
  };
  IdlePrebuilder::shared().enqueue(panel, build);
  auto* action = new QWidgetAction(menu); action->setDefaultWidget(panel); menu->addAction(action); button->setMenu(menu);
  connect(menu, &QMenu::aboutToShow, this, [this,panel,build] { build(); refresh(); panel->adjustSize(); });
  connect(menu, &QMenu::aboutToHide, this, [this] { if (preview_owned_) finish_preview(true); });
  layout.addWidget(button);
}

void Slice002Controls::refresh_features() {
  const auto& available = weight_->fontOptions().features;
  for (const auto& [field,id] : feature_fields_) {
    bool supported = true;
    const auto has = [&](const char* tag) { return available.contains(tag); };
    if (id == "text.ligatures") supported = has("liga") || has("clig");
    else if (id == "text.discretionary_ligatures") supported = has("dlig");
    else if (id == "text.contextual_alternates") supported = has("calt");
    else if (id == "text.fractions") supported = has("frac");
    else if (id == "text.slashed_zero") supported = has("zero");
    else if (id == "text.figure_style") supported = has("lnum") || has("onum");
    else if (id == "text.figure_width") supported = has("pnum") || has("tnum");
    else if (id == "text.stylistic_sets") {
      QStringList sets;
      for (int i = 1; i <= 20; ++i) if (available.contains(QStringLiteral("ss%1").arg(i,2,10,QChar('0')).toStdString())) sets.append(QString::number(i));
      supported = !sets.isEmpty(); field->setToolTip(supported ? QStringLiteral("Available stylistic sets: %1").arg(sets.join(", ")) : QStringLiteral("This font has no stylistic sets."));
    }
    // A mixed font selection is still editable across all eligible texts.
    if (!current_family_.isEmpty() && !supported) field->setEnabled(false);
  }
}

}  // namespace vecto::ui::windows
