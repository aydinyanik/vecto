#pragma once

#include <QtWidgets/QAbstractScrollArea>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {

// Apply at inspector boundaries, not individual properties. Minimum-size
// constraints propagate changing/folded content to the enclosing scroll area.
void constrain_property_content(QWidget* widget);

// Related NumericFields keep their own labels, defaults and transactions.
void pair_property_rows(QVBoxLayout* layout, QWidget* first, QWidget* second, QWidget* third = nullptr);

} // namespace vecto::ui::windows
