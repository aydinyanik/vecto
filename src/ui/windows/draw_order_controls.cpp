#include "draw_order_controls.hpp"

#include "attribute_help.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/character_draw_order.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QHBoxLayout>

#include <algorithm>

namespace vecto::ui::windows {

DrawOrderControls::DrawOrderControls(core::EditorServices& editor, std::function<void()> changed,
                                     std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("DrawOrderControls"));
  auto* layout = new QHBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  row_ = ui::make_numeric_field(QStringLiteral("Draw Order"), 0.0, {
      .object_name = QStringLiteral("attributeDrawOrder"),
      .accessible_name = QStringLiteral("Draw Order"),
      .minimum = core::kDrawOrderMinimum, .maximum = core::kDrawOrderMaximum,
      .decimals = 0, .step = 1, .keyboard_tracking = false}, this);
  auto* field = row_->editor();
  bind_attribute_help(field, QStringLiteral("game_character.draw_order"));
  bind_property_default(field, 0.0, [this](double value) { submit(value); });
  key_ = authored_property_key(editor_, std::string(core::kNodeDrawOrder), changed_, failed_, field, this);
  layout->addWidget(key_);
  layout->addWidget(row_, 1);
  connect(field, &QDoubleSpinBox::editingFinished, this, [this, field] {
    if (!refreshing_) submit(field->value());
  });
}

void DrawOrderControls::submit(double value) {
  const auto result = editor_.properties.set_properties({{std::string(core::kNodeDrawOrder), value}}, "Set Draw Order");
  if (!result.ok && failed_) failed_(QString::fromStdString(result.message));
  if (changed_) changed_();
}

void DrawOrderControls::refresh() {
  const auto& selection = editor_.session.selection().ordered;
  const auto& document = editor_.session.document();
  const bool parts = !selection.empty() && std::ranges::all_of(selection, [&](const core::Uuid& id) {
    return core::draw_order_character(document, id) != nullptr;
  });
  setVisible(parts);
  if (!parts) return;
  refreshing_ = true;
  auto* field = row_->editor();
  const QSignalBlocker block(field);
  const auto values = editor_.properties.common_properties(core::kNodeDrawOrder);
  const auto* value = values.empty() ? nullptr : &values.front();
  const auto* number = value && value->common_value ? std::get_if<double>(&*value->common_value) : nullptr;
  set_numeric_mixed(*field, !number || value->mixed, number ? std::optional<double>{*number} : std::nullopt);
  key_->refresh();
  refreshing_ = false;
}

}  // namespace vecto::ui::windows
