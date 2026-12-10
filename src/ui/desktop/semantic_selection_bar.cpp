#include "semantic_selection_bar.hpp"
#include "semantic_selection_catalog.hpp"
#include "../numeric_field.hpp"
#include "../tablet_input.hpp"
#include "../windows/menu_button.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/swatch.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QVBoxLayout>
#include <set>
#include <utility>

namespace vecto_desktop {
using namespace vecto::core;
using vecto::ui::windows::MenuButton;
namespace {
QComboBox* combo(QHBoxLayout* row, const char* name, const QStringList& items) {
  auto* box = new QComboBox;
  box->setAccessibleName(name); box->setToolTip(name); box->setObjectName("Semantic" + QString::fromUtf8(name));
  box->addItems(items); row->addWidget(box); return box;
}
QScrollArea* scroll_row(QWidget* parent, QWidget* content) {
  auto* scroll = new QScrollArea(parent); scroll->setWidget(content); scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame); scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded); return scroll;
}
// Each dropdown item carries its enum value, so item order never has to match enum order.
template <class E>
QComboBox* enum_combo(QHBoxLayout* row, const char* name, std::initializer_list<std::pair<QString, E>> items, E current) {
  auto* box = combo(row, name, {});
  for (const auto& [label, value] : items) box->addItem(label, static_cast<int>(value));
  box->setCurrentIndex(box->findData(static_cast<int>(current)));
  return box;
}
template <class E> E combo_value(const QComboBox* box) { return static_cast<E>(box->currentData().toInt()); }
bool numeric(SimilarProperty property) {
  return property != SimilarProperty::blend_mode && property != SimilarProperty::object_type && property != SimilarProperty::font_family;
}
// The switches below have no default, so a new SimilarProperty must be classified here.
bool color_tolerance(SimilarProperty property) {
  switch (property) {
    case SimilarProperty::fill_color: case SimilarProperty::stroke_color: case SimilarProperty::fill_stroke_color:
    case SimilarProperty::fill_paint: case SimilarProperty::stroke_paint: case SimilarProperty::style_tags:
    case SimilarProperty::appearance: return true;
    case SimilarProperty::stroke_width: case SimilarProperty::stroke_style: case SimilarProperty::opacity:
    case SimilarProperty::blend_mode: case SimilarProperty::effects: case SimilarProperty::object_type:
    case SimilarProperty::width: case SimilarProperty::height: case SimilarProperty::size:
    case SimilarProperty::aspect_ratio: case SimilarProperty::rotation: case SimilarProperty::font_family:
    case SimilarProperty::font_style: case SimilarProperty::font_size: case SimilarProperty::text_formatting: return false;
  }
  return false;
}
bool per_entry(SimilarProperty property) {
  switch (property) {
    case SimilarProperty::fill_color: case SimilarProperty::stroke_color: case SimilarProperty::fill_stroke_color:
    case SimilarProperty::fill_paint: case SimilarProperty::stroke_paint: case SimilarProperty::stroke_width:
    case SimilarProperty::stroke_style: return true;
    case SimilarProperty::opacity: case SimilarProperty::blend_mode: case SimilarProperty::style_tags:
    case SimilarProperty::effects: case SimilarProperty::appearance: case SimilarProperty::object_type:
    case SimilarProperty::width: case SimilarProperty::height: case SimilarProperty::size:
    case SimilarProperty::aspect_ratio: case SimilarProperty::rotation: case SimilarProperty::font_family:
    case SimilarProperty::font_style: case SimilarProperty::font_size: case SimilarProperty::text_formatting: return false;
  }
  return false;
}
}
SemanticSelectionBar::SemanticSelectionBar(const Document& doc, SemanticSelectionQuery query, QWidget* parent)
    : QFrame(parent), document_(doc), query_(std::move(query)), primary_reference_(query_.references) {
  setObjectName("SemanticSelectionBar"); setAccessibleName("Semantic selection preview");
  vecto::ui::TabletInput::enable_mouse_capture(*this);
  setFrameShape(QFrame::StyledPanel); setAutoFillBackground(true);
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(8, 6, 8, 6); layout->setSpacing(4);
  auto* header = new QHBoxLayout;
  auto* title = new QLabel("Selection Preview", this);
  auto font = title->font(); font.setBold(true); title->setFont(font); header->addWidget(title);
  count_ = new QLabel(this); count_->setObjectName("SemanticSelectionCount"); header->addWidget(count_); header->addStretch();
  accept_ = new QPushButton("Accept", this); accept_->setObjectName("SemanticSelectionAccept");
  auto* cancel_button = new QPushButton("Cancel", this); cancel_button->setObjectName("SemanticSelectionCancel");
  header->addWidget(accept_); header->addWidget(cancel_button); layout->addLayout(header);
  connect(accept_, &QPushButton::clicked, this, [this] { const auto callback = accept; if (callback) callback(); });
  connect(cancel_button, &QPushButton::clicked, this, [this] { const auto callback = cancel; if (callback) callback(); });
  auto* options = new QWidget(this); auto* row = new QHBoxLayout(options); row->setContentsMargins(0, 0, 0, 0);
  auto* scope = enum_combo(row, "Scope", {
      {query_.context && doc.find_group(*query_.context) ? "Entered group" : "Current artboard", SemanticScope::context},
      {"Whole document", SemanticScope::document}, {"Current selection", SemanticScope::selection},
      {"Selected branches", SemanticScope::branches}}, query_.scope);
  auto* combine = enum_combo(row, "Combine", {{"Replace", SemanticCombine::replace}, {"Add", SemanticCombine::add},
      {"Subtract", SemanticCombine::subtract}, {"Intersect", SemanticCombine::intersect}}, query_.combine);
  connect(scope, &QComboBox::currentIndexChanged, this, [this, scope] { query_.scope = combo_value<SemanticScope>(scope); notify(); });
  connect(combine, &QComboBox::currentIndexChanged, this, [this, combine] { query_.combine = combo_value<SemanticCombine>(combine); notify(); });
  auto* inclusion = new MenuButton(options); inclusion->setText("Include"); inclusion->setPopupMode(QToolButton::InstantPopup);
  auto* inclusion_menu = new QMenu(inclusion); inclusion->setMenu(inclusion_menu); row->addWidget(inclusion);
  const auto flag = [&](const char* label, bool SemanticSelectionQuery::*member) {
    auto* action = inclusion_menu->addAction(label); action->setCheckable(true);
    connect(action, &QAction::toggled, this, [this, member](bool on) { query_.*member = on; notify(); });
  };
  flag("Hidden objects", &SemanticSelectionQuery::include_hidden);
  flag("Selection-locked objects", &SemanticSelectionQuery::include_locked);
  flag("Nested procedural source objects", &SemanticSelectionQuery::include_sources);
  auto* references = combo(row, "References", {"Primary reference", "Any originally selected"});
  connect(references, &QComboBox::currentIndexChanged, this, [this](int i) {
    query_.references = i == 1 ? query_.original : primary_reference_; notify();
  });
  auto* pick = new QPushButton("Pick Reference", options); pick->setObjectName("SemanticSelectionPickReference"); row->addWidget(pick);
  connect(pick, &QPushButton::clicked, this, [this] { if (pick_reference) pick_reference(); });
  row->addStretch();
  auto* options_scroll = scroll_row(this, options); options_scroll->setFixedHeight(46); layout->addWidget(options_scroll);
  auto* conditions = new QWidget(this); rows_ = new QVBoxLayout(conditions); rows_->setContentsMargins(0, 0, 0, 0); rows_->setSpacing(4);
  auto* scroll = scroll_row(this, conditions); scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  scroll->setMinimumHeight(44); layout->addWidget(scroll, 1);
  auto* footer = new QHBoxLayout;
  auto* add = new MenuButton(this); add->setText("Add Condition (AND)"); add->setPopupMode(QToolButton::InstantPopup);
  auto* menu = new QMenu(add); add->setMenu(menu);
  semantic_selection_menu(*menu, this, [this](SemanticCondition c) { query_.conditions.push_back(std::move(c)); rebuild_conditions(); notify(); });
  footer->addWidget(add); reference_ = new QLabel(this); footer->addWidget(reference_); footer->addStretch();
  layout->addLayout(footer); rebuild_conditions();
}
void SemanticSelectionBar::notify() { if (changed) changed(); }
void SemanticSelectionBar::set_reference(const Uuid& id) {
  primary_reference_ = {id}; query_.references = {id};
  if (auto* mode = findChild<QComboBox*>("SemanticReferences")) mode->setCurrentIndex(0);
  notify();
}
void SemanticSelectionBar::set_result(std::size_t count, bool needs_reference, const QString& name) {
  count_->setText(QString::number(static_cast<qulonglong>(count)) + " objects");
  accept_->setEnabled(!needs_reference);
  reference_->setText(needs_reference ? "Pick a reference on the canvas or in Objects" :
      (query_.references.empty() ? "Current-frame properties" : query_.references.size() > 1 ? "Fixed original references" : "Reference: " + name));
  reference_->setToolTip("Preview uses the paused current frame. Enter accepts; Escape cancels. Pan and zoom remain available.");
}
void SemanticSelectionBar::rebuild_conditions() {
  while (auto* item = rows_->takeAt(0)) {
    if (item->widget()) { item->widget()->hide(); item->widget()->deleteLater(); }
    delete item;
  }
  for (std::size_t i = 0; i < query_.conditions.size(); ++i) {
    auto* widget = new QWidget(this); auto* row = new QHBoxLayout(widget); row->setContentsMargins(0, 0, 0, 0);
    auto* choice = new MenuButton(widget); choice->setText(semantic_selection_label(query_.conditions[i]));
    choice->setPopupMode(QToolButton::InstantPopup); row->addWidget(choice);
    auto* menu = new QMenu(choice); choice->setMenu(menu);
    semantic_selection_menu(*menu, this, [this, i](SemanticCondition c) { query_.conditions[i] = std::move(c); rebuild_conditions(); notify(); });
    auto& condition = query_.conditions[i];
    if (condition.kind == SemanticConditionKind::similar) {
      const auto property = condition.property;
      if (numeric(property)) {
        auto* tolerance = new vecto::ui::ScrubbableDoubleSpinBox(widget);
        tolerance->setObjectName("SemanticSelectionTolerance"); tolerance->setFieldLabel("Tolerance");
        tolerance->setAccessibleName("Similarity tolerance"); tolerance->setRange(0, property == SimilarProperty::rotation ? 180 : 100);
        tolerance->setDecimals(1); tolerance->setSingleStep(1); tolerance->setScrubStep(.5); tolerance->setDefaultValue(0);
        tolerance->setValue(condition.tolerance); tolerance->setMinimumWidth(145);
        const bool colors = color_tolerance(property);
        tolerance->setSuffix(property == SimilarProperty::rotation ? "°" : colors ? "" : "%");
        tolerance->setToolTip(colors ? "0 = exact. Colors use perceptual CIELAB distance; other numeric settings use percent difference. Gradient stops are compared individually." :
            property == SimilarProperty::rotation ? "World rotation difference in degrees; 0 = exact." :
            property == SimilarProperty::opacity ? "Object opacity difference in percentage points; 0 = exact. This does not measure rendered transparency." :
            "Relative numeric difference in percent; 0 = exact. Dimensions use evaluated world-space visual bounds.");
        row->addWidget(tolerance);
        connect(tolerance, &QDoubleSpinBox::valueChanged, this, [this, i](double value) { query_.conditions[i].tolerance = value; notify(); });
      }
      if (per_entry(property)) {
        auto* mode = enum_combo(row, "Appearance entries", {{"Active entry", SemanticEntryMode::active},
            {"Any enabled entry", SemanticEntryMode::any_enabled}, {"Whole enabled stack", SemanticEntryMode::whole_stack}}, condition.entries);
        mode->setToolTip("Active uses the active reference entry (first enabled entry if none); candidates use their first enabled entry of that kind.");
        connect(mode, &QComboBox::currentIndexChanged, this, [this, i, mode] { query_.conditions[i].entries = combo_value<SemanticEntryMode>(mode); notify(); });
      }
      if (property == SimilarProperty::effects || property == SimilarProperty::style_tags) {
        auto* mode = combo(row, "Comparison", property == SimilarProperty::effects ? QStringList{"Effect settings", "Effect types only"} : QStringList{"Similar style contents", "Linked style identity"});
        mode->setCurrentIndex(condition.identity ? 1 : 0);
        connect(mode, &QComboBox::currentIndexChanged, this, [this, i](int value) { query_.conditions[i].identity = value == 1; notify(); });
      }
    } else if (condition.kind == SemanticConditionKind::name_contains || condition.kind == SemanticConditionKind::name_prefix) {
      auto* text = new QLineEdit(QString::fromStdString(condition.value), widget); text->setPlaceholderText("Object name (case-insensitive)");
      text->setAccessibleName("Name filter"); row->addWidget(text);
      connect(text, &QLineEdit::textChanged, this, [this, i](const QString& value) { query_.conditions[i].value = value.toStdString(); notify(); });
    } else if (condition.kind == SemanticConditionKind::type) {
      if (condition.value.starts_with("paint:")) {
        auto* target = enum_combo(row, "Paint target", {{"Fill or stroke", SemanticPaintTarget::either},
            {"Fill", SemanticPaintTarget::fill}, {"Stroke", SemanticPaintTarget::stroke}}, condition.paint_target);
        connect(target, &QComboBox::currentIndexChanged, this, [this, i, target] { query_.conditions[i].paint_target = combo_value<SemanticPaintTarget>(target); notify(); });
      }
      if (condition.value == "effects" || condition.value.starts_with("effect:")) {
        auto* types = combo(row, "Effect type", {"Any effect"}); types->setItemData(0, "effects");
        std::set<std::string> seen;
        for (const auto& style : document_.appearance.style_definitions()) for (const auto& effect : style.effects)
          if (seen.insert(effect.type_discriminator).second)
            types->addItem(QString::fromUtf8(effect_type_display_name(effect.type).data()), QString::fromStdString("effect:" + effect.type_discriminator));
        types->setCurrentIndex(types->findData(QString::fromStdString(condition.value)));
        connect(types, &QComboBox::currentIndexChanged, this, [this, i, types] { query_.conditions[i].value = types->currentData().toString().toStdString(); notify(); });
      }
    } else {
      auto* resource = combo(row, "Resource", {});
      const auto add = [&](const Uuid& id, std::string_view name) { resource->addItem(QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())), QString::fromStdString(id.text())); };
      if (condition.kind == SemanticConditionKind::using_swatch) {
        for (const auto& swatch : document_.swatches.swatches().swatches) add(swatch.id, swatch.name);
      } else if (condition.kind == SemanticConditionKind::using_style) {
        for (const auto& style : document_.appearance.style_definitions()) add(style.id, style.name);
      } else {
        const auto order = [](const Uuid& a, const Uuid& b) { return a.text() < b.text(); };
        std::set<Uuid, decltype(order)> sources(order);
        if (condition.kind == SemanticConditionKind::using_instance) {
          for (const auto& instance : document_.instances()) sources.insert(instance.source);
        } else {
          const auto collect = [&](const auto& entries) {
            for (const auto& entry : entries)
              if (entry.material.type == FillMaterialType::pattern && entry.material.pattern_source)
                sources.insert(*entry.material.pattern_source);
          };
          for (const auto& appearance : document_.appearance.appearances()) collect(appearance.base_entries);
          for (const auto& style : document_.appearance.style_definitions()) collect(style.entries);
        }
        for (const auto& id : sources) add(id, document_.name_of(id));
      }
      const auto selected = resource->findData(QString::fromStdString(condition.resource.text()));
      if (selected >= 0) resource->setCurrentIndex(selected);
      condition.resource = Uuid{resource->currentData().toString().toStdString()};
      if (!resource->count()) resource->setPlaceholderText("No resources in this document");
      connect(resource, &QComboBox::currentIndexChanged, this, [this, i, resource] {
        query_.conditions[i].resource = Uuid{resource->currentData().toString().toStdString()}; notify();
      });
    }
    row->addStretch();
    if (query_.conditions.size() > 1) {
      auto* remove = new QPushButton("Remove", widget); row->addWidget(remove);
      connect(remove, &QPushButton::clicked, this, [this, i] { query_.conditions.erase(query_.conditions.begin() + static_cast<std::ptrdiff_t>(i)); rebuild_conditions(); notify(); });
    }
    rows_->addWidget(widget);
  }
  rows_->addStretch();
}
} // namespace vecto_desktop
