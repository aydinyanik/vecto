[[nodiscard]] std::optional<core::Point> origin_circle() const;

[[nodiscard]] bool circle_handle_visible(std::size_t index) const;

[[nodiscard]] QString shape_resize_warning(const core::Document& document) const;

// Why the selected animation layer refuses these channels on the selected objects; empty when it holds them.
[[nodiscard]] QString layer_refusal(std::initializer_list<std::string_view> channels) const;

// Why the selected animation layer refuses what this handle writes; empty when it can hold it.
[[nodiscard]] QString layer_handle_refusal(TransformHandle handle) const;

[[nodiscard]] std::array<QPointF, 10> transform_handle_points() const;

struct DeformerHandleLayout final {
  std::array<QPointF, 260> points{};
  std::size_t count{};
};

[[nodiscard]] DeformerHandleLayout deformer_handle_layout() const;

enum class FieldCanvasHandle : std::uint8_t {
  position, rotation, width, height, radius, size, depth
};

struct FieldHandleLayout final {
  core::Rect local_bounds{-0.5, -0.5, 1.0, 1.0};
  core::Point origin{};
  core::Point rotation_anchor{};
  std::vector<std::vector<core::Point>> guides;
  std::array<core::Point, 6> controls{};
  std::array<FieldCanvasHandle, 6> kinds{};
  std::array<bool, 6> square{};
  std::size_t count{};
};

[[nodiscard]] FieldHandleLayout field_handle_layout() const;
// A canvas point in the Field's local axes, read along each axis as the camera shows it. Nothing
// when the Field is not shown through a camera.
[[nodiscard]] std::optional<core::SpatialPoint> field_view_local(const core::FieldIntent&, core::Point canvas) const;
[[nodiscard]] bool graph_field_handle_editable(TransformHandle) const;
[[nodiscard]] std::vector<core::AnimationPropertyAddress> graph_field_handle_addresses(TransformHandle) const;
[[nodiscard]] std::optional<renderer::CanvasOverlay> graph_canvas_overlay() const;

// The generic handles of the node the Node Graphs panel views (product_canvas_graph_node_handles.cpp,
// procedural-materials.md 6.3). The node's settings are copied: a drag edits the document.
struct GraphNodeHandleLayout final {
  core::Uuid node, graph, owner;  // the viewed node, its graph, and the object owning its tracks
  core::PropertyGraphNode settings, wiring;
  core::AffineTransform owner_world;
  core::GraphHandleContext context;
  std::vector<core::GraphNodeHandle> handles;
};
[[nodiscard]] std::optional<GraphNodeHandleLayout> graph_node_handle_layout() const;
[[nodiscard]] core::GraphHandleValues graph_node_handle_values(const GraphNodeHandleLayout&) const;
// `field` of the viewed node and of the same nodes selected with it (multi-editing).
[[nodiscard]] std::vector<core::AnimationPropertyAddress> graph_node_field_addresses(
    const GraphNodeHandleLayout&, std::string_view field) const;
[[nodiscard]] std::vector<core::AnimationPropertyAddress> graph_node_handle_addresses(TransformHandle) const;
bool append_graph_node_handles(renderer::CanvasOverlay&) const;
[[nodiscard]] std::optional<TransformHandle> hit_graph_node_handle(QPointF point) const;
// The viewed node is the selected FX or Rasterize member of an object graph, whose FX or
// gradient handles the canvas shows.
[[nodiscard]] bool graph_member_selected() const;
bool begin_graph_node_handle(TransformHandle, QPointF point);
bool apply_graph_node_handle_sample(QPointF point);
core::ActionResult reset_graph_node_handle(TransformHandle);
std::optional<core::GraphNodeHandle> graph_node_drag_;
core::Point graph_node_grab_{};  // the pointer's offset from the dragged handle, owner-local

// The Move tool's box on a selected Transform FX (in a stack or as an FX node) or a viewed
// Transform node (product_canvas_transform_box.cpp): it edits the FX's or node's own Position,
// Rotation, Scale and Pivot, never the object's transform.
struct TransformBoxLayout final {
  TransformBox box;
  core::AffineTransform owner_world;
  std::optional<core::EffectSelection> effect;  // the Transform FX
  std::optional<GraphNodeHandleLayout> node;    // else the Transform node
};
[[nodiscard]] std::optional<TransformBoxLayout> transform_box_layout() const;
// The box handles on screen, in the Move tool's order: corners and sides, rotate, pivot.
[[nodiscard]] std::array<QPointF, 10> transform_box_view_points(const TransformBoxLayout&) const;
[[nodiscard]] std::optional<TransformHandle> hit_transform_box(QPointF point) const;
[[nodiscard]] std::vector<core::AnimationPropertyAddress> transform_box_addresses(TransformHandle) const;
// Draws the box with the Move tool's handles; false when no box shows.
bool apply_transform_box_overlay(renderer::CanvasOverlay&) const;
bool begin_transform_box_drag(TransformHandle, QPointF point);
bool apply_transform_box_sample(QPointF point);
core::ActionResult reset_transform_box_handle(TransformHandle);
std::optional<TransformBoxLayout> transform_box_drag_;
core::Point transform_box_start_pointer_{};  // owner-local
double transform_box_angle_delta_{}, transform_box_pointer_angle_{};

[[nodiscard]] std::optional<TransformHandle> hit_transform_handle(QPointF point) const;
