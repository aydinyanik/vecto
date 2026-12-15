#pragma once
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/tool_commands.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/core/text_commands.hpp"
#include "vecto/core/style_commands.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/deformer_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/motion_commands.hpp"
#include "vecto/core/alignment_commands.hpp"
#include "vecto/core/editorial_commands.hpp"
#include "vecto/core/reference_commands.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/camera_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/pencil_commands.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/swatch_commands.hpp"
#include "vecto/core/data_source_commands.hpp"
#include "vecto/core/material_commands.hpp"
#include "vecto/core/solid_commands.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/mask_commands.hpp"
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/splat_point_commands.hpp"

namespace vecto::core {

// The editor: owns the document session state (EditorCore) and every command area. Callers reach an
// area through its named member: editor.session.document(), editor.timeline.current_frame().
class Editor final : public EditorCore {
 public:
  Editor();
  explicit Editor(Document document);

 private:
  SessionCommands session_commands_{*this};
  AutomationCommands automation_commands_{*this};
  PropertyCommands properties_commands_{*this};
  EvaluationCommands evaluation_commands_{*this};
  PublishedFrame frame_{*this};
  ToolCommands tools_commands_{*this};
  PaintLayerCommands paint_layers_commands_{*this};
  PointTagCommands point_tags_commands_{*this};
  TextCommands text_commands_{*this};
  StyleCommands styles_commands_{*this};
  AppearanceCommands appearance_commands_{*this};
  PathCommands paths_commands_{*this};
  DeformerCommands deformers_commands_{*this};
  HierarchyCommands hierarchy_commands_{*this};
  FieldCommands fields_commands_{*this};
  CreationCommands creation_commands_{*this};
  TimelineCommands timeline_commands_{*this};
  EffectCommands effects_commands_{*this};
  MotionCommands motion_commands_{*this};
  AlignmentCommands alignment_commands_{*this};
  EditorialCommands editorial_commands_{*this};
  ReferenceCommands references_commands_{*this};
  ImageCommands images_commands_{*this};
  PerspectiveCommands perspective_commands_{*this};
  CameraCommands cameras_commands_{*this};
  DrawingLayerCommands drawing_layers_commands_{*this};
  PencilCommands pencil_commands_{*this};
  ArtboardCommands artboards_commands_{*this};
  ColorCommands colors_commands_{*this};
  PhysicsCommands physics_commands_{*this};
  NodeGraphCommands node_graphs_commands_{*this};
  SwatchCommands swatches_commands_{*this};
  DataSourceCommands data_sources_commands_{*this};
  MaterialCommands materials_commands_{*this};
  SolidCommands solids_commands_{*this};
  ConstraintCommands constraints_commands_{*this};
  TrackingCommands tracking_commands_{*this};
  MaskCommands masks_commands_{*this};
  SplatPointCommands splat_points_commands_{*this};
};

}  // namespace vecto::core
