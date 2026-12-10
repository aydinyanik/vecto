#include "generate_controls.hpp"
#include "collapsible_attribute_section.hpp"
#include "fluid_inspector_layout.hpp"
#include <QtWidgets/QHBoxLayout>

namespace vecto::ui::windows {
// FLIP Fluid and Granular rows follow the shared groups; related numbers share a row.
void GenerateControls::build_fluid_controls(const std::vector<core::PropertyDescriptor>& descriptors) {
  auto* outer_body = body_;
  auto* outer_form = form_;
  const auto find = [&](std::string_view id) -> const core::PropertyDescriptor* {
    const auto found = std::ranges::find(descriptors, id, &core::PropertyDescriptor::id);
    return found == descriptors.end() ? nullptr : &*found;
  };
  std::vector<std::string_view> placed;
  for (const auto& section : fluid_inspector_sections) {
    if (std::ranges::none_of(section.rows, [&](const auto& row) { return find(row.first) || find(row.second); })) continue;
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
      const auto* first = find(row.first);
      const auto* second = row.second.empty() ? nullptr : find(row.second);
      if (!first) { first = second; second = nullptr; }
      if (!first) continue;
      placed.push_back(first->id);
      if (second && first->type == core::PropertyType::number && second->type == core::PropertyType::number) {
        placed.push_back(second->id);
        auto* pair = new QWidget(body_);
        auto* layout = new QHBoxLayout(pair);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(4);
        layout->addWidget(rows_.number(*first, pair));
        layout->addWidget(rows_.number(*second, pair));
        form_->addRow(pair);
        continue;
      }
      add_control(*first);
      if (second) { placed.push_back(second->id); add_control(*second); }
    }
    body_ = outer_body;
    form_ = outer_form;
  }
  // Rows outside the shared table stay reachable below the groups.
  for (const auto& descriptor : descriptors)
    if (std::ranges::find(placed, descriptor.id) == placed.end()) add_control(descriptor);
}
} // namespace vecto::ui::windows
