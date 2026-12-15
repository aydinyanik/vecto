#pragma once
// The command areas an Editor owns, as references. UI code holds EditorServices instead of the
// whole Editor and includes the area headers whose members it calls; callers write
// `editor.session.document()` or `editor.timeline.current_frame()` either way.

namespace vecto::core {

class SessionCommands;
class PropertyCommands;
class EvaluationCommands;
class PublishedFrame;
class ToolCommands;
class PaintLayerCommands;
class PointTagCommands;
class TextCommands;
class StyleCommands;
class AppearanceCommands;
class PathCommands;
class DeformerCommands;
class HierarchyCommands;
class FieldCommands;
class CreationCommands;
class TimelineCommands;
class EffectCommands;
class MotionCommands;
class AlignmentCommands;
class EditorialCommands;
class ReferenceCommands;
class ImageCommands;
class PerspectiveCommands;
class CameraCommands;
class DrawingLayerCommands;
class PencilCommands;
class ArtboardCommands;
class ColorCommands;
class PhysicsCommands;
class NodeGraphCommands;
class SwatchCommands;
class DataSourceCommands;
class MaterialCommands;
class SolidCommands;
class ConstraintCommands;
class TrackingCommands;
class MaskCommands;
class AutomationCommands;
class SplatPointCommands;

struct EditorServices {
  SessionCommands& session;
  PropertyCommands& properties;
  EvaluationCommands& evaluation;
  PublishedFrame& frame;
  ToolCommands& tools;
  PaintLayerCommands& paint_layers;
  PointTagCommands& point_tags;
  TextCommands& text;
  StyleCommands& styles;
  AppearanceCommands& appearance;
  PathCommands& paths;
  DeformerCommands& deformers;
  HierarchyCommands& hierarchy;
  FieldCommands& fields;
  CreationCommands& creation;
  TimelineCommands& timeline;
  EffectCommands& effects;
  MotionCommands& motion;
  AlignmentCommands& alignment;
  EditorialCommands& editorial;
  ReferenceCommands& references;
  ImageCommands& images;
  PerspectiveCommands& perspective;
  CameraCommands& cameras;
  DrawingLayerCommands& drawing_layers;
  PencilCommands& pencil;
  ArtboardCommands& artboards;
  ColorCommands& colors;
  PhysicsCommands& physics;
  NodeGraphCommands& node_graphs;
  SwatchCommands& swatches;
  MaterialCommands& materials;
  SolidCommands& solids;
  ConstraintCommands& constraints;
  TrackingCommands& tracking;
  MaskCommands& masks;
  AutomationCommands& automation;
  SplatPointCommands& splat_points;
  DataSourceCommands& data_sources;
};

}  // namespace vecto::core
