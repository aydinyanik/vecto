#pragma once
#include "vecto/core/node_graph_groups.hpp"
#include <QWidget>

namespace vecto::ui::windows {
// `boundary`: the sockets are an FX Graph group's boundary wires (fx_graph_groups.hpp),
// which are renamed and reordered only.
bool edit_graph_group_interface(core::NodeGraphTag& graph, QWidget* parent, bool boundary = false);
}
