#pragma once
#include "vecto/core/document_value_types.hpp"
class QWidget;
class QTreeView;
namespace vecto::core {struct EditorServices;}
namespace vecto::ui::windows {
void hover_material(QWidget&, const core::Uuid&);
core::Uuid hovered_material(const QWidget&);
void install_material_relationships(QTreeView&, core::EditorServices&);
}
