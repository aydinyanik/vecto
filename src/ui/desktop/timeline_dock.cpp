#include "timeline_dock.hpp"

#include "../windows/attribute_help.hpp"
#include "../windows/node_graph_viewer_canvas.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/timeline_panel.hpp"
#include "../windows/timeline_resize_handle.hpp"
#include "../windows/ui_icons.hpp"
#include "vecto/application/workspace.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtCore/QSettings>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QPushButton>

namespace vecto_desktop {

using vecto::ui::windows::TimelinePanel;
using vecto::ui::windows::TimelineResizeHandle;

TimelineDock::TimelineDock(DesktopShell& shell, std::function<void()> edited, QWidget* parent)
    : QFrame(parent), shell_(shell) {
  setObjectName(QStringLiteral("timeline"));
  resize_handle_ = new TimelineResizeHandle(shell_.workspace(),
      [this] { shell_.apply_layout(); },
      [this] { if (!shell_.automated_session()) shell_.persist_layout(); }, this);
  toggle_ = new QPushButton(this);
  toggle_->setProperty("mutedDockButton", true);
  vecto::ui::windows::set_icon_button(toggle_, u"panel-bottom-open", QStringLiteral("Expand timeline"));
  vecto::ui::windows::bind_attribute_help(toggle_, QStringLiteral("TimelineExpand"));
  connect(toggle_, &QPushButton::clicked, this, [this] {
    auto& workspace = shell_.workspace();
    workspace.timeline_expanded = !workspace.timeline_expanded;
    shell_.apply_layout();
    shell_.persist_layout();
  });
  transport_ = new TimelinePanel(
      shell_.editor(), std::move(edited), [this] { shell_.canvas().submit_playback_tick(); },
      [this](QString error) { shell_.show_warning(error); }, this);
  transport_->particleReplay = [this] {
    std::pair<std::uint64_t,std::uint64_t> progress{};
    const auto& scene=shell_.editor().frame.scene();
    if(!scene.layers_3d)return progress;
    const auto metrics=shell_.canvas().metrics();
    for(const auto& replay:metrics.particle_replay)if(const auto request=replay.request.lock()) {
      const auto contains=[&](const auto& commands) {
        return std::ranges::any_of(commands,[&](const auto& command){return command.particles==request;});
      };
      if(contains(scene.layers_3d->outer_program) || std::ranges::any_of(scene.layers_3d->layers,
          [&](const auto& layer){return contains(layer.body_program);})) {
        progress.first+=replay.completed_ticks;progress.second+=replay.target_ticks;
      }
    }
    return progress;
  };
  transport_->graphEditorCreated = [this](vecto::ui::windows::NodeGraphPanel& graph) {
    auto* graph_viewer = graph.viewer();
    auto* graph_viewer_canvas = new vecto::ui::windows::NodeGraphViewerCanvas(graph_viewer);
    graph_viewer_canvas->failed = [this](QString error) { shell_.show_warning(error); };
    graph_viewer->setRenderer(graph_viewer_canvas, [graph_viewer_canvas](const auto& value) { graph_viewer_canvas->setValue(value); });
  };
  transport_->frameScrubbed = [this] { shell_.sync_panels({.value_preview = true}); };
  transport_->frameArtboard = [this](const vecto::core::Uuid& id) { shell_.canvas().frame_item(id); };
  transport_->valuePreviewed = [this] { shell_.sync_panels({.value_preview = true}); };
  transport_->setKeysRequested = [this](const std::vector<std::string>& properties) {
    auto& canvas = shell_.canvas();
    if (canvas.node_tool_active() || canvas.corner_tool_active()) return canvas.set_point_keys();
    return shell_.editor().timeline.add_or_update_keys(properties);
  };
  transport_->expandRequested = [this] {
    auto& workspace = shell_.workspace();
    workspace.animation_mode = true;
    workspace.timeline_expanded = true;
    shell_.apply_layout();
    if (!shell_.automated_session()) shell_.persist_layout();
  };
  // Restore only after graphEditorCreated is installed so the remembered Node
  // Graph receives its production viewer renderer when it is created lazily.
  auto* mode = transport_->findChild<QComboBox*>(QStringLiteral("timelineMode"));
  if (!shell_.automated_session()) {
    const auto saved = QSettings().value(QStringLiteral("animation/lastEditor"), mode->currentText()).toString();
    const int index = mode->findText(saved);
    if (index >= 0) mode->setCurrentIndex(index);
  }
  connect(mode, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, mode](int) {
    if (!shell_.automated_session())
      QSettings().setValue(QStringLiteral("animation/lastEditor"), mode->currentText());
  });
}

bool TimelineDock::owns_key_events(const QWidget* widget) const {
  return widget && (widget == resize_handle_ || transport_->ownsEditorWidget(widget));
}

void TimelineDock::sync(QJsonObject* section_timings, bool position_tangent_preview) {
  transport_->refresh(section_timings, position_tangent_preview);
}

void TimelineDock::apply_layout(const QRect& geometry, bool forced_collapse) {
  const auto& workspace = shell_.workspace();
  // Outside Animation Mode the panel shows only an expanded Node Graph editor;
  // while it is collapsed the tool rail carries its expand toggle.
  const bool graph_only = !workspace.animation_mode;
  setVisible(geometry.height() > 0);
  setGeometry(geometry);
  const bool resizable = workspace.timeline_expanded && !forced_collapse;
  // Keep the entire raster splitter inside the raster timeline. A transparent
  // sibling straddling the native DirectComposition canvas can retain old pixels.
  const int inset = resizable ? TimelineResizeHandle::strip_height : 2;
  if (graph_only) {
    vecto::ui::windows::set_icon_button(toggle_, u"panel-bottom-close", QStringLiteral("Collapse Node Graph"));
    vecto::ui::windows::bind_attribute_help(toggle_, QStringLiteral("NodeGraphPanelToggle"));
  } else {
    vecto::ui::windows::set_icon_button(
        toggle_, workspace.timeline_expanded ? u"panel-bottom-close" : u"panel-bottom-open",
        workspace.timeline_expanded ? QStringLiteral("Minimize timeline") : QStringLiteral("Expand timeline"));
    vecto::ui::windows::bind_attribute_help(toggle_, QStringLiteral("TimelineExpand"));
  }
  const bool graph_panel = graph_only && geometry.height() > 0;
  transport_->setNodeGraphOnly(graph_panel);
  // Beside the Node Graph alone, the toggle shares the graph toolbar buttons'
  // vertical span so both icons centre identically; in Animation Mode it sits
  // at the ruler.
  constexpr int kToggleSize = 28;
  if (graph_panel) {
    const auto [top, height] = transport_->graphEditor()->toolbarButtonSpan();
    toggle_->setGeometry(4, inset + top, kToggleSize, height);
  } else {
    toggle_->setGeometry(4, inset + 4, kToggleSize, kToggleSize);
  }
  transport_->setExpanded(resizable);
  transport_->setGeometry(40, inset, width() - 48, height() - inset - 2);
  transport_->dockModeRail(this, 3, inset);
  resize_handle_->setVisible(resizable);
  resize_handle_->setDisplayedHeight(geometry.height());
  resize_handle_->setGeometry(0, 0, width(), TimelineResizeHandle::strip_height);
  resize_handle_->raise();
}

}  // namespace vecto_desktop
