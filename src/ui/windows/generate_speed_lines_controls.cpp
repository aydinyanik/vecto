#include "generate_controls.hpp"
#include "menu_button.hpp"
#include "speed_lines_inspector_layout.hpp"
#include "vecto/core/property_commands.hpp"
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QMenu>

namespace vecto::ui::windows {
// Speed Lines rows follow the FX's collapsible groups; related numbers share a row.
void GenerateControls::build_speed_lines_controls(const std::vector<core::PropertyDescriptor>& descriptors) {
  auto* outer_body = body_;
  auto* outer_form = form_;
  const auto find = [&](std::string_view id) -> const core::PropertyDescriptor* {
    const auto found = std::ranges::find(descriptors, id, &core::PropertyDescriptor::id);
    return found == descriptors.end() ? nullptr : &*found;
  };
  std::vector<std::string_view> placed;
  for (const auto& section : speed_lines_inspector_sections) {
    if (!section.title.empty()) {
      body_ = new QWidget(outer_body);
      form_ = new QFormLayout(body_);
      form_->setContentsMargins(0, 0, 0, 0);
      form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
      auto* fold = new CollapsibleAttributeSection(
          QString::fromUtf8(section.title.data(), qsizetype(section.title.size())), body_, outer_body);
      // Groups keep their content height; spare panel height stays below them.
      fold->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
      outer_form->addRow(fold);
    }
    for (const auto& row : section.rows) {
      if (row.first == "speed_lines.preset") {
        add_speed_lines_presets();
        speed_lines_rows_.push_back({form_, form_->rowCount() - 1, std::string(row.first)});
        continue;
      }
      const auto* first = find(row.first);
      const auto* second = row.second.empty() ? nullptr : find(row.second);
      if (!first) continue;
      placed.push_back(first->id);
      const int index = form_->rowCount();
      if (second && first->type == core::PropertyType::number && second->type == core::PropertyType::number) {
        placed.push_back(second->id);
        auto* pair = new QWidget(body_);
        auto* layout = new QHBoxLayout(pair);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(4);
        auto* a = rows_.number(*first, pair);
        auto* b = rows_.number(*second, pair);
        layout->addWidget(a);
        layout->addWidget(b);
        form_->addRow(pair);
        speed_lines_rows_.push_back({form_, index, first->id, second->id, a, b});
        continue;
      }
      add_control(*first);
      speed_lines_rows_.push_back({form_, index, first->id});
    }
  }
  body_ = outer_body;
  form_ = outer_form;
  // Generator rows outside the shared table (none today) stay reachable.
  for (const auto& descriptor : descriptors)
    if (std::ranges::find(placed, descriptor.id) == placed.end()) {
      const int index = form_->rowCount();
      add_control(descriptor);
      speed_lines_rows_.push_back({form_, index, descriptor.id});
    }
  refresh_speed_lines_visibility(descriptors);
}

bool GenerateControls::hide_speed_lines_property(std::string_view id, const std::vector<core::PropertyDescriptor>& descriptors) {
  // Speed Lines rows follow Layout, Style and Boil Hold; mixed selections show everything.
  const auto common = [&](std::string_view key) -> const core::PropertyValue* {
    const auto found = std::ranges::find(descriptors, key, &core::PropertyDescriptor::id);
    return found == descriptors.end() || found->mixed || !found->common_value ? nullptr : &*found->common_value;
  };
  core::SpeedLinesSettings settings;
  const auto* layout = common("speed_lines.layout");
  const auto* style = common("speed_lines.style");
  const auto* hold = common("speed_lines.boil_hold");
  if (!layout || !style || !hold) return false;
  const auto* layout_name = std::get_if<std::string>(layout);
  const auto* style_name = std::get_if<std::string>(style);
  const auto* hold_value = std::get_if<double>(hold);
  if (!layout_name || !style_name || !hold_value) return false;
  const auto parsed_layout = core::parse_speed_lines_enum<core::SpeedLinesLayout>(*layout_name);
  const auto parsed_style = core::parse_speed_lines_enum<core::SpeedLinesStyle>(*style_name);
  if (!parsed_layout || !parsed_style) return false;
  settings.layout = *parsed_layout; settings.style = *parsed_style; settings.boil_hold = std::int32_t(*hold_value);
  return !core::speed_lines_property_applies(settings, id, false);
}

void GenerateControls::refresh_speed_lines_visibility(const std::vector<core::PropertyDescriptor>& descriptors) {
  for (const auto& row : speed_lines_rows_) {
    const bool first = !hide_speed_lines_property(row.first, descriptors);
    const bool second = row.second_widget && !hide_speed_lines_property(row.second, descriptors);
    if (row.first_widget) row.first_widget->setVisible(first);
    if (row.second_widget) row.second_widget->setVisible(second);
    row.form->setRowVisible(row.row, first || second);
  }
}

// One undoable edit applies a Speed Lines look; Center, the clear zone, Seed
// and colors stay as authored.
void GenerateControls::add_speed_lines_presets() {
  auto* button = new MenuButton(body_);
  button->setObjectName(QStringLiteral("Generate_speed_lines.preset"));
  button->setText(QStringLiteral("Choose Preset"));
  button->setAccessibleName(QStringLiteral("Speed Lines Presets"));
  auto* menu = new QMenu(button);
  for (std::size_t i = 0; i < core::speed_lines_preset_labels.size(); ++i) {
    const auto label = core::speed_lines_preset_labels[i];
    connect(menu->addAction(QString::fromUtf8(label.data(), qsizetype(label.size()))), &QAction::triggered, this, [this, i] {
      const auto patch = core::speed_lines_preset(core::SpeedLinesPreset(i));
      std::vector<core::PropertyEdit> edits;
      if (patch.layout) edits.push_back({"speed_lines.layout", std::string(core::speed_lines_enum_name(*patch.layout))});
      if (patch.style) edits.push_back({"speed_lines.style", std::string(core::speed_lines_enum_name(*patch.style))});
      for (const auto& p : core::speed_lines_properties())
        if (patch.*p.patch && !core::speed_lines_fx_only(p.id)) edits.push_back({std::string(p.id), *(patch.*p.patch)});
      for (const auto& p : core::speed_lines_integers())
        if (patch.*p.patch) edits.push_back({std::string(p.id), double(*(patch.*p.patch))});
      finish(editor_.properties.set_properties(edits, "Apply Speed Lines Preset"));
    });
  }
  button->setMenu(menu);
  form_->addRow(QStringLiteral("Preset"), button);
}
}  // namespace vecto::ui::windows
