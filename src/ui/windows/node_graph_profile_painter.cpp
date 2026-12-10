#include "node_graph_profile_painter.hpp"
#include "ui_theme.hpp"
#include "vecto/core/graph_profiles.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include <QtCore/QCoreApplication>
#include <QtGui/QPainter>
#include <QtGui/QResizeEvent>
#include <QtWidgets/QLabel>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QStyleOptionTabWidgetFrame>
#include <QtWidgets/QTabBar>
#include <QtWidgets/QTabWidget>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <vector>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {
const NodeGraphProfileSpec& node_graph_profile_spec(core::PropertyGraphNodeKind kind) {
  using K = core::PropertyGraphNodeKind;
  static const NodeGraphProfileSpec curve{"nodeGraphCurveMapProfile", " / Input → Output", {"Curve"}, {"curve-map"}};
  static const NodeGraphProfileSpec blend{"nodeGraphBlendProfiles", " / Progress", {"Shape"}, {"blend-shape"}};
  static const auto field = [] {
    NodeGraphProfileSpec result{"nodeGraphFieldProfiles", " / Influence", {"Remap", "Along Path", "Envelope", "Response", "Noise"}, {}};
    for (const auto name : core::kGraphFieldProfiles) result.names.emplace_back(name);
    return result;
  }();
  static const auto trim = [] {
    NodeGraphProfileSpec result{"nodeGraphTrimProfiles", " / Iterations", {"Count", "Length", "Speed"}, {}};
    for (const auto name : core::kGraphTrimProfiles) result.names.emplace_back(name);
    return result;
  }();
  static const NodeGraphProfileSpec empty;
  if (kind == K::curve_map) return curve;
  if (kind == K::blend_geometry) return blend;
  if (kind == K::field) return field;
  return kind == K::trim_curve ? trim : empty;
}
std::vector<bool> node_graph_profiles_used(const core::PropertyGraphNode& node) {
  std::vector<bool> used(node_graph_profile_spec(node.kind).names.size(), true);
  if (node.kind != core::PropertyGraphNodeKind::field) return used;
  const auto kind = core::graph_field_node_kind(node);
  for (std::size_t i = 0; i < used.size(); ++i) used[i] = core::graph_field_profile_used(kind, i);
  return used;
}
int node_graph_profile_tab(const core::PropertyGraphNode& node, int tab) {
  const auto used = node_graph_profiles_used(node);
  if (used.empty()) return 0;
  tab = std::clamp(tab, 0, int(used.size()) - 1);
  if (used[std::size_t(tab)]) return tab;
  const auto first = std::ranges::find(used, true);
  return first == used.end() ? 0 : int(first - used.begin());
}
void layout_node_graph_profile_page(QWidget& page, QWidget& caption, QWidget& curve) {
  auto* layout = new QVBoxLayout(&page);
  layout->setContentsMargins(2, 2, 2, 2); layout->setSpacing(3);
  layout->addWidget(&caption); layout->addWidget(&curve);
}
class NodeGraphProfilePainter::Tabs : public QTabWidget {
 public:
  class Bar : public QTabBar {
   public:
    void paint(QPainter& p) const {
      p.save(); p.translate(pos());
      if (testAttribute(Qt::WA_StyledBackground)) {
        // The live bar fills its styled background behind the tabs and scroll buttons.
        QStyleOption option; option.initFrom(this); option.rect = rect();
        style()->drawPrimitive(QStyle::PE_Widget, &option, &p, this);
      }
      // Tabs that overflow scroll under the live bar's scroll buttons.
      const auto buttons = findChildren<QToolButton*>(Qt::FindDirectChildrenOnly);
      QRect clip = rect();
      for (const auto* button : buttons) if (button->isVisibleTo(this)) clip.setRight(std::min(clip.right(), button->geometry().left() - 1));
      p.save(); p.setClipRect(clip, Qt::IntersectClip);
      for (int i = 0; i < count(); ++i) {
        if (!isTabVisible(i)) continue;
        QStyleOptionTab option; initStyleOption(&option, i);
        option.state &= ~(QStyle::State_HasFocus | QStyle::State_MouseOver);
        style()->drawControl(QStyle::CE_TabBarTab, &option, &p, this);
      }
      p.restore();
      for (auto* button : buttons) {
        if (!button->isVisibleTo(this)) continue;
        QStyleOptionToolButton option; option.initFrom(button);
        option.rect = button->geometry(); option.arrowType = button->arrowType();
        option.features = QStyleOptionToolButton::Arrow; option.subControls = QStyle::SC_ToolButton;
        option.toolButtonStyle = Qt::ToolButtonIconOnly; option.iconSize = button->iconSize();
        option.state &= ~(QStyle::State_HasFocus | QStyle::State_MouseOver);
        if (button->isEnabled()) option.state |= QStyle::State_Enabled;
        style()->drawComplexControl(QStyle::CC_ToolButton, &option, &p, button);
      }
      p.restore();
    }
  };
  Tabs(QWidget& theme, core::PropertyGraphNodeKind kind) : QTabWidget(&theme) {
    hide(); setAttribute(Qt::WA_TranslucentBackground); setFocusPolicy(Qt::NoFocus);
    const auto& spec = node_graph_profile_spec(kind); setObjectName(spec.object_name);
    setTabBar(new Bar);
    for (const auto& label : spec.labels) {
      auto* page = new QWidget(this);
      auto* caption = new QLabel(label + spec.caption_suffix, page);
      // The live caption sits in ComponentKeyRow, whose vertical policy is Maximum.
      caption->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
      auto* curve = new QWidget(page); curve->setMinimumHeight(190);
      layout_node_graph_profile_page(*page, *caption, *curve);
      captions.push_back(caption); curves.push_back(curve); addTab(page, label);
    }
    set_themed_style_sheet(*this, "QLabel{background:transparent;}");
  }
  QRectF paint(QPainter& p, QRect rect, int tab, const std::vector<bool>& used) {
    for (int i = 0; i < count(); ++i) setTabVisible(i, std::size_t(i) >= used.size() || used[std::size_t(i)]);
    setCurrentIndex(tab); resize(rect.size());
    QResizeEvent resize(size(), size()); resizeEvent(&resize);
    QStyleOptionTabWidgetFrame frame; initStyleOption(&frame);
    // QTabWidget defers its private layout while hidden. Use its own style's
    // tab/content rectangles, then the same page layout as the live control.
    tabBar()->setGeometry(style()->subElementRect(QStyle::SE_TabWidgetTabBar, &frame, this));
    // A hidden bar defers its resize event, which lays out overflow scroll buttons.
    QResizeEvent bar_resize(tabBar()->size(), tabBar()->size()); QCoreApplication::sendEvent(tabBar(), &bar_resize);
    auto* stack = findChild<QStackedWidget*>();
    stack->setGeometry(style()->subElementRect(QStyle::SE_TabWidgetTabContents, &frame, this));
    stack->layout()->setGeometry(stack->contentsRect());
    currentWidget()->setGeometry(stack->contentsRect());
    currentWidget()->layout()->setGeometry(currentWidget()->rect());
    p.save(); p.translate(rect.topLeft());
    frame.rect = style()->subElementRect(QStyle::SE_TabWidgetTabPane, &frame, this);
    style()->drawPrimitive(QStyle::PE_FrameTabWidget, &frame, &p, this);
    // QWidget paints these styled child backgrounds after the tab pane. They
    // also cover its rounded inner corners in the live profile control.
    const QWidget* backgrounds[]{stack, currentWidget()};
    for (const auto* widget : backgrounds) {
      p.save(); p.translate(widget->mapTo(this, QPoint{}));
      if (widget->autoFillBackground()) p.fillRect(widget->rect(), widget->palette().brush(widget->backgroundRole()));
      if (widget->testAttribute(Qt::WA_StyledBackground)) {
        QStyleOption background; background.initFrom(widget);
        widget->style()->drawPrimitive(QStyle::PE_Widget, &background, &p, widget);
      }
      p.restore();
    }
    static_cast<Bar*>(tabBar())->paint(p);
    const auto* caption = captions[tab];
    const QRect caption_rect(caption->mapTo(this, QPoint{}), caption->size());
    p.setFont(caption->font()); p.setPen(caption->palette().color(QPalette::WindowText));
    p.drawText(caption_rect, Qt::AlignLeft | Qt::AlignVCenter, caption->text());
    p.restore();
    return QRectF(curves[tab]->mapTo(this, QPoint{}), curves[tab]->size()).translated(rect.topLeft());
  }
  std::vector<QLabel*> captions;
  std::vector<QWidget*> curves;
};
NodeGraphProfilePainter::NodeGraphProfilePainter(QWidget& theme)
    : trim_(std::make_unique<Tabs>(theme, core::PropertyGraphNodeKind::trim_curve)),
      blend_(std::make_unique<Tabs>(theme, core::PropertyGraphNodeKind::blend_geometry)),
      curve_(std::make_unique<Tabs>(theme, core::PropertyGraphNodeKind::curve_map)),
      field_(std::make_unique<Tabs>(theme, core::PropertyGraphNodeKind::field)) {}
NodeGraphProfilePainter::~NodeGraphProfilePainter() = default;
NodeGraphProfilePainter::Tabs& NodeGraphProfilePainter::tabs(core::PropertyGraphNodeKind kind) const {
  using K = core::PropertyGraphNodeKind;
  return *(kind == K::curve_map ? curve_ : kind == K::blend_geometry ? blend_ : kind == K::field ? field_ : trim_);
}
void NodeGraphProfilePainter::refreshTheme() {
  refresh_themed_widget(*trim_); refresh_themed_widget(*blend_); refresh_themed_widget(*curve_); refresh_themed_widget(*field_);
}
int NodeGraphProfilePainter::height(core::PropertyGraphNodeKind kind) const { return std::max(244, tabs(kind).minimumSizeHint().height()); }
QRectF NodeGraphProfilePainter::paintChrome(QPainter& p, QRect rect, core::PropertyGraphNodeKind kind, int tab,
                                            const std::vector<bool>& used) {
  return tabs(kind).paint(p, rect, tab, used);
}
}
