#pragma once
// Link to Track from a field's context menu (docs/features/motion-tracking.md 4.6): Link to Track
// on any eligible numeric or Vec2D field (and Link X / Link Y to Track on a Vec2D component
// field) creates a track link and opens its Node FX controls with the track sampler already
// armed, so the next click on a marker links the track. Also the Track Sample pickers outside
// those controls: a hand-built graph's Node FX card row and the node graph card.
#include "vecto/core/animation.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/track_ref.hpp"

#include <QtCore/QString>

#include <functional>
#include <optional>
#include <vector>

class QMenu;
class QObject;
class QWidget;

namespace vecto::core { struct EditorServices; }

namespace vecto::ui::windows {
class NodeGraphNode;
QWidget* make_graph_track_picker(core::EditorServices&, const core::NodeGraphRef&, const core::Uuid& node, QWidget* scope,
    std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent = nullptr);

// Adds Link to Track for the targets no link drives yet (after Link Property). `show_controls`
// opens the field's Node FX controls; the new links' samplers arm when those controls appear.
void add_track_link_actions(QMenu&, core::EditorServices&, const std::vector<core::AnimationPropertyAddress>& targets,
                            QWidget* field, QObject* receiver, bool enabled, std::function<void()> changed,
                            std::function<void(QString)> failed, std::function<void()> show_controls);
// Track links whose sampler arms when their controls are next built (one shot).
void request_track_link_sampling(const std::vector<core::NodeGraphRef>&);
[[nodiscard]] bool take_track_link_sampling(const std::vector<core::NodeGraphRef>&);
// After the sampler of a just-created link stops without a pick (Escape, a click elsewhere, another
// tool): undoes the Link to Track step when nothing else was recorded since, so no empty link is
// left behind. True when it undid; false once the track was picked or other history intervened.
bool abandon_unpicked_track_links(core::EditorServices&);

// Sets the track of the Track Sample `node` in graph `ref` (one undo step); none clears it. A track
// link's own Track Sample is retargeted through the link command, which re-captures its Offset.
[[nodiscard]] QString assign_graph_track(core::EditorServices&, const core::NodeGraphRef&, const core::Uuid& node,
                                         const std::optional<core::TrackRef>&);
// A Node FX card row picking the track of a hand-built graph's Track Sample.
[[nodiscard]] QWidget* make_track_sample_row(core::EditorServices&, const core::NodeGraphRef&, const core::Uuid& node,
                                             std::function<void()> changed, std::function<void(QString)> failed,
                                             QWidget* parent);
// The node graph card's track picker; `scope` is the panel (cards live in a graphics scene).
void bind_track_sample_card(core::EditorServices&, NodeGraphNode&, const core::NodeGraphRef&, QWidget* scope,
                            std::function<void()> changed, std::function<void(QString)> failed);
}  // namespace vecto::ui::windows
