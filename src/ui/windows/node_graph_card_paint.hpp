#pragma once
#include "vecto/core/node_graph.hpp"
#include <QtCore/QRectF>
#include <QtCore/QString>
#include <cstdint>
class QPainter;
class QWidget;
namespace vecto::ui::windows {
QString node_graph_card_title(const core::PropertyGraphNode& node);
QString node_graph_card_output_text(const core::PropertyGraphNode& node,
    const std::optional<core::GraphValue>& inspected, double frame, double fps);
// `header_icons` reserves room for that many header tab icons at the top right.
void paint_node_graph_card(QPainter& painter, QRectF body, core::PropertyGraphNodeKind kind,
    const QString& title, bool selected, bool diagnostic, const QWidget& theme, QRectF exposed = {}, int header_icons = 0);
// The Node and Fields tab icons of a card with Field sockets (procedural-materials.md,
// MAT-012), card-local: glyphs only, no border or background.
enum class NodeGraphCardTab : std::uint8_t { node, fields };
QRectF node_graph_card_tab_rect(QRectF body, NodeGraphCardTab tab);
void paint_node_graph_card_tabs(QPainter& painter, QRectF body, NodeGraphCardTab active, const QWidget& theme);
void paint_node_graph_socket(QPainter& painter, QPointF point, const QString& type, const QWidget& theme);
}
