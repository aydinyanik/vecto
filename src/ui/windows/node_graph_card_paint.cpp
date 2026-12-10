#include "node_graph_card_paint.hpp"
#include "node_graph_port_types.hpp"
#include "ui_icons.hpp"
#include "ui_theme_colors.hpp"
#include "vecto/core/node_graph_native.hpp"
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include "vecto/core/property_graph_node_kind.hpp"
namespace vecto::ui::windows {
namespace {
constexpr double kTabIcon = 14;
constexpr double kTabStride = 20;
}  // namespace
QString node_graph_card_title(const core::PropertyGraphNode& node) {
  const auto native = core::graph_native_type(node);
  const auto family = native ? QString::fromStdString(native->label) : QString::fromUtf8(core::graph_family_label(node.kind).data());
  return (node.name.empty() ? family : QString::fromStdString(node.name)) + (node.settings_source.empty() ? "" : " · Instance");
}
QString node_graph_card_output_text(const core::PropertyGraphNode& node,
    const std::optional<core::GraphValue>& inspected, double frame, double fps) {
  using K = core::PropertyGraphNodeKind;
  if (node.kind == K::time_frame) return QString::number(frame, 'g', 9) + "  ·  Frame";
  if (node.kind == K::time_seconds) return QString::number(frame / fps, 'g', 9) + "  ·  Seconds";
  if (node.kind == K::time_fps) return QString::number(fps, 'g', 9) + "  ·  FPS";
  if (node.kind == K::viewer) return "Preview connected value";
  if (node.kind == K::output_particles) return "Publish owner's particle population";
  if (node.kind == K::output_geometry) return "Replace attached object's geometry";
  if (inspected) return QString::fromStdString(core::graph_value_text(*inspected));
  if (core::graph_is_vector_math(node.kind)) return core::graph_vector_scalar_output(node.kind) ? "Value" : "Vector";
  return "Output";
}
void paint_node_graph_card(QPainter& p, QRectF body, core::PropertyGraphNodeKind kind,
    const QString& title, bool selected, bool diagnostic, const QWidget& theme, QRectF exposed, int header_icons) {
  const auto fill = neutral_theme_color(QColor("#2C3033"), &theme);
  // Interior row damage cannot affect the header, rounded edges, shadow or selection border.
  if (!exposed.isEmpty() && body.adjusted(5, 32, -5, -5).contains(exposed)) {
    p.fillRect(exposed, fill); return;
  }
  const qreal radius = ui_corner_radius(4, &theme);
  const qreal shadow_radius = ui_corner_radius(5, &theme);
  p.save(); p.translate(body.topLeft()); body.moveTopLeft({});
  p.setPen(Qt::NoPen); p.setBrush(QColor(0, 0, 0, 65)); p.drawRoundedRect(body.translated(1, 3), shadow_radius, shadow_radius);
  p.setBrush(fill); p.drawRoundedRect(body, radius, radius);
  QPainterPath clip; clip.addRoundedRect(body, radius, radius); p.save(); p.setClipPath(clip, Qt::IntersectClip);
  using K = core::PropertyGraphNodeKind;
  QColor header = neutral_theme_color(QColor("#394C57"), &theme);
  // A graph's Input and Output nodes (FX Graph, group interface) stand apart from its other nodes.
  // The tint mixes into the themed header, so its text keeps the theme's contrast.
  const auto tint = [&](QColor hue) {
    constexpr float amount = .42f;
    return QColor::fromRgbF(header.redF() + (hue.redF() - header.redF()) * amount,
                            header.greenF() + (hue.greenF() - header.greenF()) * amount,
                            header.blueF() + (hue.blueF() - header.blueF()) * amount);
  };
  if (kind == K::fx_input || kind == K::group_input) header = tint(QColor("#6A5ACD"));
  else if (kind == K::fx_output || kind == K::group_output) header = tint(QColor("#B0508C"));
  else if (kind == core::PropertyGraphNodeKind::write_property) header = neutral_theme_color(QColor("#544137"), &theme);
  else if (kind == core::PropertyGraphNodeKind::number) header = neutral_theme_color(QColor("#464449"), &theme);
  else if (!core::graph_has_input_values(kind)) header = neutral_theme_color(QColor("#354F49"), &theme);
  p.fillRect(QRectF(0, 0, body.width(), 27), header); p.restore(); p.setBrush(Qt::NoBrush);
  if (diagnostic) {
    p.setPen(QPen(QColor("#C8444C"), 3)); p.drawRoundedRect(body, radius, radius);
    QPen stripe(QColor("#E36A70"), 3); stripe.setCapStyle(Qt::FlatCap); stripe.setDashPattern({4., 4.});
    p.setPen(stripe); p.drawRoundedRect(body, radius, radius);
  } else {
    p.setPen(QPen(theme_color(QColor(selected ? "#E9A76A" : "#141515"), &theme), selected ? 1.5 : 1));
    p.drawRoundedRect(body, radius, radius);
  }
  p.setPen(theme_color(QColor("#DDDDDD"), &theme));
  const double icons = header_icons * kTabStride;
  p.drawText(QRectF(12, 0, body.width() - 28 - icons, 27), Qt::AlignVCenter,
             p.fontMetrics().elidedText(title, Qt::ElideRight, static_cast<int>(body.width() - 28 - icons)));
  p.restore();
}
QRectF node_graph_card_tab_rect(QRectF body, NodeGraphCardTab tab) {
  const double right = body.right() - 8 - (tab == NodeGraphCardTab::node ? kTabStride : 0);
  return {right - kTabIcon, body.top() + (27 - kTabIcon) / 2, kTabIcon, kTabIcon};
}
void paint_node_graph_card_tabs(QPainter& p, QRectF body, NodeGraphCardTab active, const QWidget& theme) {
  const auto dpr = p.device() ? p.device()->devicePixelRatioF() : 1.0;
  for (const auto tab : {NodeGraphCardTab::node, NodeGraphCardTab::fields}) {
    // The active tab's glyph takes the accent colour; the other stays muted.
    const auto color = tab == active ? theme_color(QColor("#E9A76A"), &theme) : neutral_theme_color(QColor("#8E949B"), &theme);
    const auto rect = node_graph_card_tab_rect(body, tab);
    const auto icon = ui_icon_pixmap(tab == NodeGraphCardTab::node ? u"sliders-horizontal" : u"shapes",
                                     rect.size().toSize(), color.name().toUtf8(), dpr);
    if (!icon.isNull()) p.drawPixmap(rect.topLeft(), icon);
  }
}
void paint_node_graph_socket(QPainter& p, QPointF point, const QString& type, const QWidget& theme) {
  const auto types = type.split(" / "); const QRectF socket(point - QPointF(5, 5), QSizeF(10, 10));
  p.setPen(Qt::NoPen);
  for (qsizetype i = 0; i < types.size(); ++i) {
    p.setBrush(graph_socket_color(types[i]));
    if (types.size() == 1) p.drawEllipse(socket);
    else p.drawPie(socket, i * 5760 / types.size(), (i + 1) * 5760 / types.size() - i * 5760 / types.size());
  }
  p.setPen(QPen(theme_color(QColor("#151717"), &theme), 1)); p.setBrush(Qt::NoBrush); p.drawEllipse(socket);
}
}
