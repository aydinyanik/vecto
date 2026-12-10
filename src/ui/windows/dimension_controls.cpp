#include "dimension_controls.hpp"
#include "animation_key_button.hpp"
#include "attribute_group_header.hpp"
#include "component_animation_controls.hpp"
#include "property_reset.hpp"
#include "font_family_popup.hpp"
#include "typography_dropdown.hpp"
#include "typography_font_options.hpp"
#include "typography_weight_control.hpp"
#include "mixed_value_widgets.hpp"
#include "vecto/core/dimension.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/text_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>

namespace vecto::ui::windows {
namespace {
constexpr std::array<std::string_view, 3> properties{"dimension.mode", "dimension.unit", "dimension.text_orientation"};
constexpr std::array<std::string_view, 1> prefixes{"dimension."};
}
DimensionControls::DimensionControls(core::EditorServices& editor, std::function<void()> changed,
    std::function<void(QString)> failed, Picker pick, NumberAdder add_number, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)),
      font_gesture_(editor_, failed_, [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
      }), pick_(std::move(pick)) {
  setObjectName(QStringLiteral("dimensionControls"));
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5); layout->setAlignment(Qt::AlignTop);
  const auto section = [&](const QString& title) {
    if (layout->count()) layout->addSpacing(6);
    layout->addWidget(new AttributeGroupTitle(title, this));
  };
  const auto pair = [&] {
    auto* row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0); row->setSpacing(6);
    layout->addLayout(row);
    return row;
  };
  section(QStringLiteral("Attachments"));
  for (std::size_t i = 0; i < 2; ++i) {
    auto* row = new QHBoxLayout;
    endpoints_[i] = new QLabel(this); endpoints_[i]->setWordWrap(true);
    auto* pick_button = new QPushButton(QStringLiteral("Pick again"), this);
    pick_button->setObjectName(i ? QStringLiteral("DimensionPickEnd") : QStringLiteral("DimensionPickStart"));
    pick_button->setAccessibleName(i ? QStringLiteral("Pick Dimension end point") : QStringLiteral("Pick Dimension start point"));
    row->addWidget(endpoints_[i], 1); row->addWidget(pick_button); layout->addLayout(row);
    connect(pick_button, &QPushButton::clicked, this, [this, i] { if (pick_) pick_(targets_, i == 0); });
  }
  section(QStringLiteral("Measurement"));
  value_ = new QLabel(this); value_->setObjectName(QStringLiteral("DimensionMeasurement")); value_->setWordWrap(true);
  value_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  value_->setToolTip(QStringLiteral("Read-only distance between the attached points. Edit the artwork to change it. Units use 96 px per inch."));
  layout->addWidget(value_);
  const auto choice_field = [&](std::size_t i, const QString& title, const QString& name, const auto& names) {
    auto* field = new QWidget(this);
    auto* row = new QHBoxLayout(field); row->setContentsMargins(0, 0, 0, 0); row->setSpacing(6);
    auto* label = new QLabel(title, field);
    auto* choice = choices_[i] = new QComboBox(this);
    choice->setObjectName(name);
    choice->setAccessibleName(label->text()); choice->setPlaceholderText(QStringLiteral("—"));
    for (const auto entry : names) {
      const auto value = QString::fromUtf8(entry.data(), qsizetype(entry.size()));
      auto caption = value;
      if (value == QStringLiteral("artboard")) caption = QStringLiteral("Follow Artboard");
      else if (i != 1) caption[0] = caption[0].toUpper();
      choice->addItem(caption, value);
    }
    initialize_property(choice, 0); label->setBuddy(choice);
    keys_[i] = authored_property_key(editor_, std::string(properties[i]), changed_, failed_, choice, choice, true);
    row->addWidget(label); row->addWidget(choice, 1);
    connect(choice, &QComboBox::currentIndexChanged, this, [this, i, choice](int index) {
      if (refreshing_ || index < 0) return;
      const auto result = editor_.properties.set_properties({{std::string(properties[i]), choice->itemData(index).toString().toStdString()}}, "Dimension Settings");
      if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
    });
    return field;
  };
  auto* measure_row = pair();
  measure_row->addWidget(choice_field(0, QStringLiteral("Mode"), QStringLiteral("DimensionMode"), core::kDimensionModes), 1);
  measure_row->addWidget(choice_field(1, QStringLiteral("Units"), QStringLiteral("DimensionUnits"), core::kDimensionUnits), 1);
  auto* format_row = pair();
  add_number(format_row, core::kDimensionNumbers[0]);
  add_number(format_row, core::kDimensionNumbers[4]);
  section(QStringLiteral("Text"));
  setup_font(layout);
  auto* text_row = pair();
  add_number(text_row, core::kDimensionNumbers[1]);
  text_row->addWidget(choice_field(2, QStringLiteral("Orientation"), QStringLiteral("DimensionTextOrientation"), core::kDimensionTextOrientations), 1);
  text_row->setStretch(0, 1);
  section(QStringLiteral("Lines and arrows"));
  auto* lines_row = pair();
  add_number(lines_row, core::kDimensionNumbers[3]);
  add_number(lines_row, core::kDimensionNumbers[2]);
}
DimensionControls::~DimensionControls() {
  font_popup_->preview = {}; font_popup_->cancel = {}; font_popup_->commit = {};
  style_->preview = {}; style_->cancel = {}; style_->dismissed = {};
  font_gesture_.cancel({});
}
std::size_t DimensionControls::refresh() {
  refreshing_ = true;
  targets_.clear();
  const auto& doc = editor_.session.displayed_document();
  for (const auto& id : editor_.session.inspected_selection().ordered)
    if (core::dimension_of(doc, id)) targets_.push_back(id);
  setVisible(!targets_.empty());
  if (targets_.empty()) { refreshing_ = false; return 0; }
  std::array<std::optional<std::string>, 3> labels;
  for (const auto& id : targets_) {
    const auto& dimension = *core::dimension_of(doc, id);
    std::string problem;
    const auto measured = core::measure_dimension(doc, dimension, problem, core::attachment_geometry(editor_.frame.scene().items.view()));
    const std::array strings{core::attachment_label(doc, dimension.start), core::attachment_label(doc, dimension.end),
                            measured ? measured->label : "Unresolved: " + problem};
    for (std::size_t i = 0; i < labels.size(); ++i) {
      if (!labels[i]) labels[i] = strings[i];
      else if (*labels[i] != strings[i]) labels[i] = "Mixed";
    }
  }
  endpoints_[0]->setText(QStringLiteral("Start: ") + QString::fromStdString(*labels[0]));
  endpoints_[1]->setText(QStringLiteral("End: ") + QString::fromStdString(*labels[1]));
  value_->setText(QStringLiteral("Measurement: ") + QString::fromStdString(*labels[2]));
  const auto descriptors = editor_.properties.common_properties({}, prefixes);
  for (std::size_t i = 0; i < choices_.size(); ++i) {
    const auto at = std::ranges::find(descriptors, properties[i], &core::PropertyDescriptor::id);
    const auto* text = at != descriptors.end() && at->common_value ? std::get_if<std::string>(&*at->common_value) : nullptr;
    choices_[i]->setCurrentIndex(text && !at->mixed ? choices_[i]->findData(QString::fromStdString(*text)) : -1);
    if (keys_[i]) keys_[i]->refresh();
  }
  const auto family = std::ranges::find(descriptors, "dimension.font_family", &core::PropertyDescriptor::id);
  current_family_ = family != descriptors.end() && family->common_value && !family->mixed ?
      QString::fromStdString(std::get<std::string>(*family->common_value)) : QString{};
  font_->setText(current_family_.isEmpty() ? QStringLiteral("—") : current_family_);
  auto specimen = font(); if (!current_family_.isEmpty()) specimen.setFamily(current_family_);
  font_->setFont(specimen); font_key_->refresh();
  const auto style = std::ranges::find(descriptors, "dimension.font_style", &core::PropertyDescriptor::id);
  current_style_ = style != descriptors.end() && style->common_value && !style->mixed ?
      QString::fromStdString(std::get<std::string>(*style->common_value)) : QString{};
  if (!style_->preview_open()) { const QSignalBlocker block(style_); style_->setCurrentIndex(style_->findData(current_style_)); }
  const auto options_key = current_family_ + QChar(0x1f) + current_style_ + QString::number(editor_.text.fonts().size());
  if (options_key != font_options_key_) {
    font_options_key_ = options_key;
    const QSignalBlocker block(weight_);
    weight_->setFontOptions(typography_font_options(editor_, current_family_, current_style_));
  }
  const auto weight = std::ranges::find(descriptors, "dimension.font_weight", &core::PropertyDescriptor::id);
  const auto number = weight != descriptors.end() && weight->common_value ?
      std::optional<double>{std::get<double>(*weight->common_value)} : std::nullopt;
  if (number) {
    const QSignalBlocker block(weight_); const auto& options = weight_->fontOptions();
    weight_->setRange(std::min(options.minimum, *number), std::max(options.maximum, *number));
  }
  set_numeric_mixed(*weight_, weight != descriptors.end() && weight->mixed, number);
  font_->setToolTip(current_family_ + QStringLiteral("\n") + typography_weight_description(weight_->fontOptions()));
  weight_key_->refresh(); style_key_->refresh();
  refreshing_ = false;
  return 1;
}
void DimensionControls::setup_font(QVBoxLayout* layout) {
  auto* row = new QHBoxLayout;
  auto* label = new QLabel(QStringLiteral("Font"), this);
  font_ = new TypographyFamilyButton(false, this);
  font_->setObjectName(QStringLiteral("DimensionFont")); font_->setAccessibleName(QStringLiteral("Dimension font family"));
  label->setBuddy(font_); row->addWidget(label); row->addWidget(font_, 1); layout->addLayout(row);
  bind_property_default(font_, QString::fromStdString(core::DimensionIntent{}.font_family), [this](const QString& family) {
    const auto result = editor_.properties.set_properties({{"dimension.font_family", family.toStdString()}}, "Reset Dimension Font");
    if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
  });
  font_key_ = authored_property_key(editor_, "dimension.font_family", changed_, failed_, font_, font_, true);
  auto* face_row = new QHBoxLayout; face_row->setSpacing(6); layout->addLayout(face_row);
  const auto labeled = [&](const QString& title, QWidget* field) {
    auto* box = new QWidget(this); auto* fields = new QHBoxLayout(box);
    fields->setContentsMargins(0, 0, 0, 0); fields->setSpacing(6);
    auto* caption = new QLabel(title, box); caption->setBuddy(field);
    fields->addWidget(caption); fields->addWidget(field, 1); face_row->addWidget(box, 1);
  };
  weight_ = new TypographyWeightControl(this); weight_->setObjectName(QStringLiteral("DimensionFontWeight"));
  weight_key_ = authored_property_key(editor_, "dimension.font_weight", changed_, failed_, weight_, weight_, true);
  weight_->setEditingCanceledCallback([this] { font_gesture_.cancel(); });
  connect(weight_, &QDoubleSpinBox::editingFinished, this, [this] { font_gesture_.commit(); });
  connect(weight_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
    if (refreshing_) return;
    value = weight_->authoredValue(value);
    { const QSignalBlocker block(weight_); weight_->setValue(value); }
    (void)preview_font_property("dimension.font_weight", value);
  });
  style_ = new TypographyComboBox({}, this); style_->setObjectName(QStringLiteral("DimensionFontStyle"));
  style_->setAccessibleName(QStringLiteral("Dimension font style")); style_->setPlaceholderText(QStringLiteral("—"));
  style_->addItem(QStringLiteral("Normal"), QStringLiteral("Regular"));
  style_->addItem(QStringLiteral("Italic"), QStringLiteral("Italic"));
  style_->addItem(QStringLiteral("Oblique"), QStringLiteral("Oblique"));
  bind_property_default(style_, QStringLiteral("Regular"), [this](const QString& style) {
    const auto result = editor_.properties.set_properties({{"dimension.font_style", style.toStdString()}}, "Reset Dimension Style");
    if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
  });
  style_key_ = authored_property_key(editor_, "dimension.font_style", changed_, failed_, style_, style_, true);
  style_->begin = [this] { return !editor_.session.transaction_active(); };
  style_->preview = [this](int index) {
    if (index >= 0) (void)preview_font_property("dimension.font_style", style_->itemData(index).toString().toStdString());
  };
  style_->cancel = [this] { font_gesture_.cancel(); };
  style_->dismissed = [this] { refresh(); };
  connect(style_, &QComboBox::activated, this, [this](int index) {
    if (!refreshing_ && index >= 0 && preview_font_property("dimension.font_style", style_->itemData(index).toString().toStdString()))
      font_gesture_.commit();
  });
  labeled(QStringLiteral("Weight"), weight_); labeled(QStringLiteral("Style"), style_);
  font_popup_ = new FontFamilyPopup(this);
  font_popup_->preview = [this](const QString& family) { (void)preview_font(family); };
  font_popup_->cancel = [this] { font_gesture_.cancel(); };
  font_popup_->commit = [this](const QString& family) {
    if (!preview_font(family)) return false;
    bool accepted = false;
    font_gesture_.commit([&](const core::ActionResult& result) {
      accepted = result.ok;
      if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
    });
    return accepted;
  };
  font_popup_->describe_weights = [this](const QString& family) {
    return typography_weight_description(typography_font_options(editor_, family, current_style_));
  };
  font_popup_->has_variable_weights = [this](const QString& family) {
    return typography_variable_weight_axis(typography_requested_font(family, current_style_).fontTable("fvar")).has_value();
  };
  connect(font_, &QToolButton::clicked, this, [this] {
    if (font_popup_->isVisible()) { font_popup_->hide(); return; }
    if (editor_.session.transaction_active()) return;
    auto families = QFontDatabase::families(); QSet<QString> used;
    for (const auto& face : editor_.text.fonts()) families.append(QString::fromStdString(face.family));
    for (const auto& group : editor_.session.document().groups())
      if (group.dimension) used.insert(QString::fromStdString(group.dimension->font_family));
    for (const auto& text : editor_.session.document().texts()) used.insert(QString::fromStdString(text.font.family));
    font_popup_->open(*font_, std::move(families), std::move(used), current_family_);
  });
  connect(qApp, &QGuiApplication::fontDatabaseChanged, this, [this] {
    font_options_key_.clear(); refresh();
  }, Qt::QueuedConnection);
}
bool DimensionControls::preview_font(const QString& family) {
  // Restore the gesture's original weight before previewing another family;
  // a previously hovered single-face family must not leak its weight into it.
  if (font_gesture_ && preview_family_ != family) font_gesture_.cancel();
  if (!font_gesture_.begin("Dimension Font")) return false;
  preview_family_ = family;
  std::vector<core::PropertyEdit> edits{{"dimension.font_family", family.toStdString()}};
  const auto options = typography_font_options(editor_, family, current_style_);
  // A named single-face family (e.g. Segoe UI Black) explicitly chooses that
  // face's weight too. A full family retains the independently authored weight.
  if (!options.variable && options.weights.size() == 1)
    edits.push_back({"dimension.font_weight", options.weights.front().value});
  if (!font_gesture_.check(editor_.properties.stream_properties(edits))) return false;
  changed_();
  return true;
}
bool DimensionControls::preview_font_property(std::string_view property, core::PropertyValue value) {
  if (refreshing_ || !font_gesture_.begin("Dimension Font")) return false;
  if (!font_gesture_.check(editor_.properties.stream_properties({{std::string(property), std::move(value)}}))) return false;
  changed_();
  return true;
}
void DimensionControls::hideEvent(QHideEvent* event) {
  font_popup_->hide(); weight_->dismiss(); style_->hidePopup(); font_gesture_.cancel(); QWidget::hideEvent(event);
}
}
