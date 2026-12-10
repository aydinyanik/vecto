#pragma once
// Game Character export v0 (GAME-004, docs/features/game-character-export.md): a defined
// character (GAME-045, D10) becomes `name.vchar.json` plus one atlas PNG page for a
// cutout character (Bones, Groups, rigid cutouts, key-framed Actions). Every
// contribution gets one report row with one of five statuses; export is blocked while
// an included row is Refused. Format: docs/plans/game-character-runtime/format.md.
#include "vecto/application/game_character_clips.hpp"  // GAME-034
#include "vecto/application/game_character_constraints.hpp"  // GAME-020
#include "vecto/application/game_character_controls.hpp"     // GAME-022
#include "vecto/application/game_character_skins_export.hpp"  // GAME-032
#include "vecto/application/lottie_export.hpp"
#include "vecto/core/animation_clips.hpp"  // GAME-040: baked Actions in the snapshot
#include "vecto/core/blend_mode.hpp"
#include "vecto/core/bone_intent.hpp"
#include "vecto/core/game_character_intent.hpp"
#include "vecto/core/puppet_pose.hpp"  // GAME-011: solve meshes and pin recipes

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>  // GAME-013
#include <memory>      // GAME-041
#include <optional>
#include <set>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;
struct EditorServices;
struct GroupIntent;
}  // namespace vecto::core
namespace vecto_runtime::tools {
struct Reference;  // GAME-041: kept by the export for the Game Preview
}  // namespace vecto_runtime::tools

namespace vecto::application {

// export-classification.md "Statuses".
enum class GameCharacterStatus { live, converted, baked, refused, not_in_output };
[[nodiscard]] std::string_view game_character_status_name(GameCharacterStatus) noexcept;

// One contribution of the character: the Vecto object (or source) it comes from, what it
// is, its status and one plain sentence saying why and what to change.
struct GameCharacterRow final {
  std::string id;       // the object's or source's UUID text; unique per row
  core::Uuid source;    // the object or animation source; Locate selects it
  std::string name;     // the object's or source's name
  std::string feature;  // what the row is: "Bone", "Group", "Cutout", "Action", ...
  GameCharacterStatus status{GameCharacterStatus::not_in_output};
  std::string reason;
  bool excluded{};      // left out by the user; an excluded Refused row does not block
  std::optional<double> drift;  // GAME-013: a Corrections row's measured largest drift, once fitted
  // GAME-040: where `drift` is largest. An Action frame: `drift_action` names the Action and
  // `drift_frame` is the Action-local frame. The rest pose: empty Action, frame 0. A test pose
  // of the corrections fit (a joint sweep or a random pose): empty Action, no frame.
  std::string drift_action;
  std::optional<double> drift_frame;
};

// Character space (format.md section 2): origin at the export root's rest pivot,
// X right, Y down, document units, degrees clockwise.
enum class GameCharacterNodeKind {
  group,
  bone,
  external_target,  // GAME-020: an object outside the character that a constraint follows
};
struct GameCharacterNode final {
  core::Uuid id;
  std::string name;
  std::optional<std::size_t> parent;  // index into nodes; parents come first
  GameCharacterNodeKind kind{GameCharacterNodeKind::group};
  double x{}, y{}, rotation{}, scale_x{1}, scale_y{1};  // rest, relative to the parent node
  core::Point origin;  // the Vecto pivot; children and position keys are shifted by it
  core::Point key_offset;  // rest position minus the authored position (a re-parenting prefix's move)
  bool keys_exact{true};   // keys play the same in the game (the prefix only moves the node)
  core::BoneIntent bone;  // Bones only
};

// A rigid cutout: one slot holding one region attachment on its nearest node.
struct GameCharacterPart final {
  core::Uuid id;
  std::string name;
  std::size_t node{};
  core::BlendMode blend{core::BlendMode::normal};
  bool clip_mask{};  // GAME-034: a Live clip's own artwork (its row is the Clip row)
};

enum class GameCharacterInterpolation { step, linear, bezier };
struct GameCharacterKey final {
  double frame{};  // action-local frame
  double value{};
  GameCharacterInterpolation interpolation{GameCharacterInterpolation::linear};
  // Bezier only: control points in the interval's normalized time and value change
  // (runtime/spec/format.md section 8).
  double cx1{}, cy1{}, cx2{}, cy2{};
};
struct GameCharacterTrack final {
  std::size_t node{};
  std::string channel;  // translate_x, translate_y, rotate, scale_x, scale_y, stretch
  std::vector<GameCharacterKey> keys;
  // GAME-020: a constraint's Strength (channel "strength"): the index into constraints.program.
  std::optional<std::size_t> constraint;
};
// GAME-031: an event of an Action at an action-local frame, with its own payload.
struct GameCharacterEventKey final {
  core::Uuid id;  // the Vecto event
  std::string name;
  double frame{};  // action-local, in [0, duration]
  std::int32_t integer{};
  double number{};
  std::string text;
};
struct GameCharacterAction final {
  core::Uuid id;  // the animation source
  std::string name;
  double frame_rate{30}, duration{};
  bool loop{};
  std::vector<GameCharacterTrack> tracks;
  std::vector<GameCharacterEventKey> events;  // GAME-031: ordered by frame
};
// GAME-031: event definitions are unique by name across the character (runtime/spec/format.md
// 6.7). The first key of a name, in Action order and then frame order, defines it: its ID and
// its payload become the definition's ID and defaults. Every key names its definition and
// overrides the payload fields that differ from the defaults (6.8 table 3).
struct GameCharacterEventDefinition final {
  core::Uuid id;
  std::string name;
  std::int32_t integer{};
  double number{};
  std::string text;
};
struct GameCharacterEventTable final {
  std::vector<GameCharacterEventDefinition> definitions;
  std::vector<std::vector<std::size_t>> keys;  // per Action, per event key: its definition
};
[[nodiscard]] GameCharacterEventTable game_character_event_table(const std::vector<GameCharacterAction>& actions);

// GAME-010: a Weighted Rig Binding whose bound parts export as mesh attachments
// (game_character_mesh.hpp).
struct GameCharacterBinding final {
  core::Uuid id;                   // the Rig Binding deformer
  std::vector<std::size_t> parts;  // plan parts it moves (parts with weights)
  std::vector<std::size_t> bones;  // plan node of each route Bone, in route order
  bool live_mesh{};  // GAME-011: a Mesh binding exported as Live Mesh (game_character_live_mesh.hpp)
  bool corrections{};  // GAME-013: a Live Mesh binding also fitted as corrections (game_character_corrections.hpp)
  bool curve_follow{};  // GAME-014: a Curve Follow binding, Live (game_character_curve_follow.hpp)
  bool delta_mush{};    // GAME-014: a Weighted binding with Delta Mush, fitted as corrections
};

// GAME-033: a Drawing Layer (game_character_sequence.hpp): its part is its slot; its cels are
// the frames; each Action carrying exposures for it gives a step track of frame indices
// (-1: nothing). `sequence` false: a plain cutout (one cel that no Action changes).
struct GameCharacterSequenceTrack final {
  core::Uuid action;  // the animation source
  std::vector<GameCharacterKey> keys;
};
struct GameCharacterSequence final {
  std::size_t part{};
  std::vector<core::Uuid> cels;      // frame order: the layer's children
  std::optional<std::size_t> setup;  // cel shown at rest (frame 0); nullopt: nothing
  std::vector<GameCharacterSequenceTrack> tracks;
  bool sequence{true};
  // DRAWKEYS: names of the Actions whose Show Drawing keys are merged into their track.
  std::vector<std::string> keyed_by;
};

// GAME-035: a Group, Bone or part with a Draw Order (game_character_draw_order.hpp): its rest
// value and, per Action that keys it, a step track of whole numbers.
struct GameCharacterDrawOrderTrack final {
  core::Uuid action;  // the animation source
  std::vector<GameCharacterKey> keys;
};
struct GameCharacterDrawOrderEntry final {
  core::Uuid object;
  std::optional<std::size_t> node;  // plan node (a Group or Bone), or
  std::optional<std::size_t> part;  // plan part (its slot)
  std::int32_t offset{};
  std::vector<GameCharacterDrawOrderTrack> tracks;
};

// Document-only plan: hierarchy, parts, actions and the report rows that need no
// rendering. Rendering adds rows (group compositing, empty parts, atlas size).
struct GameCharacterPlan final {
  core::Uuid root;
  std::string name;  // output file stem
  core::GameCharacterIntent settings;
  double frame_rate{30};
  std::vector<GameCharacterNode> nodes;
  std::vector<GameCharacterPart> parts;
  std::vector<GameCharacterAction> actions;
  std::vector<GameCharacterRow> rows;
  GameCharacterConstraints constraints;  // GAME-020 (game_character_constraints.hpp)
  std::vector<GameCharacterBinding> bindings;  // GAME-010
  std::vector<GameCharacterSequence> sequences;  // GAME-033: Drawing Layers
  GameCharacterSkins skins;  // GAME-032 (game_character_skins_export.hpp)
  GameCharacterControls controls;  // GAME-022 (game_character_controls.hpp)
  // GAME-044: the other defined characters naming the same Shared Atlas (document order) and
  // their file name stems; they export together with this one (game_character_shared_atlas.hpp).
  std::vector<core::Uuid> partners;
  std::vector<std::string> partner_names;
  GameCharacterClips clips;  // GAME-034: bounds, clips, attach points (game_character_clips.hpp)
  std::vector<GameCharacterDrawOrderEntry> draw_order;  // GAME-035 (game_character_draw_order.hpp)
  [[nodiscard]] bool exportable() const noexcept;
  // Included rows with this status.
  [[nodiscard]] std::size_t count(GameCharacterStatus) const noexcept;
};

// Why `root` cannot be exported as a Game Character, or empty: a defined character (GAME-045,
// D10) on a plain Group or Bone, with valid Game Export settings, on an artboard.
[[nodiscard]] std::string game_character_problem(const core::Document&, const core::Uuid& root);
// `excluded`: row ids the user left out (the row's part, action or subtree).
// GAME-040: `baked` (the export's bake passes, game_character_bake.hpp) replaces Actions of the
// same id and adds the Actions of retargeted clips; the rows stay those of the document.
[[nodiscard]] GameCharacterPlan plan_game_character(const core::Document&, const core::Uuid& root,
                                                    const std::set<std::string>& excluded = {},
                                                    std::span<const core::AnimationSource> baked = {});

// --- Atlas ---------------------------------------------------------------------------
struct PackSize final {
  std::uint32_t width{}, height{};
};
struct PackPlacement final {
  std::uint32_t x{}, y{};  // top-left of the region's own pixels on the page
  bool rotated{};          // stored a quarter turn clockwise (width and height swap)
};
struct PackOptions final {
  std::uint32_t padding{2};   // transparent pixels between extruded regions and at the edge
  std::uint32_t extrude{1};   // edge pixels repeated around each region
  bool allow_rotation{};
  std::uint32_t max_size{4096};
};
struct PackResult final {
  bool fitted{};
  std::uint32_t width{}, height{};  // power-of-two page
  std::vector<PackPlacement> placements;
};
// MaxRects (best short side fit) on the smallest power-of-two page that holds every size.
[[nodiscard]] PackResult pack_rectangles(std::span<const PackSize>, const PackOptions&);
// GAME-044: several pages of at most `max_size` when one does not hold every size. One page
// is pack_rectangles' result; otherwise the sizes, largest first, fill a page each in turn
// (each fitting size goes on the first page with room), and each page then shrinks to the
// smallest power of two that still holds its sizes. Not fitted when a size alone is too large.
struct PackPage final {
  std::uint32_t width{}, height{};
};
struct PackPagesResult final {
  bool fitted{};
  std::vector<PackPage> pages;
  std::vector<PackPlacement> placements;
  std::vector<std::uint32_t> page_of;  // per size
};
[[nodiscard]] PackPagesResult pack_rectangle_pages(std::span<const PackSize>, const PackOptions&);

// Trim rectangle of the non-transparent pixels (alpha > 0) of a top-down RGBA8 image;
// empty (0x0) when every pixel is transparent.
struct TrimRect final {
  std::uint32_t x{}, y{}, width{}, height{};
};
[[nodiscard]] TrimRect trim_transparent(std::span<const std::uint8_t> rgba8, std::uint32_t width,
                                        std::uint32_t height) noexcept;

// The atlas convention (format.md section 2): sRGB-encoded 8-bit, RGB multiplied by
// alpha after encoding. Input: the renderer's premultiplied linear-sRGB floats.
[[nodiscard]] std::array<std::uint8_t, 4> atlas_pixel(const std::array<float, 4>& premultiplied_linear) noexcept;
[[nodiscard]] std::vector<std::uint8_t> atlas_pixels(std::span<const std::array<float, 4>> premultiplied_linear);

struct GameCharacterRegion final {
  std::size_t part{};
  std::uint32_t x{}, y{}, width{}, height{};  // trimmed pixels on the page (unrotated size)
  bool rotated{};
  std::uint32_t offset_x{}, offset_y{}, original_width{}, original_height{};  // trim
  // Placement of the untrimmed image in its node's space (attachment).
  double center_x{}, center_y{}, rotation{}, scale_x{1}, scale_y{1}, width_units{}, height_units{};
  // GAME-044: the main Size's page, and the trimmed picture at every Size (atlas convention,
  // unrotated; index as GameCharacterAtlas::sizes, each `width x height` times its ratio).
  std::uint32_t page{};
  std::vector<std::vector<std::uint8_t>> pixels;
};
// GAME-010: the render mesh of a part moved by a Weighted Rig Binding: a grid over its
// trimmed atlas image, cut to the image's alpha (runtime/spec/format.md, "MESH", "WGHT").
struct GameCharacterMesh final {
  std::size_t part{};
  std::size_t binding{};    // index into GameCharacterPlan::bindings
  std::uint32_t spacing{};  // grid spacing in atlas texels
  std::vector<std::array<float, 4>> vertices;  // x, y in the part node's frame; u, v image texels
  std::vector<std::array<std::uint32_t, 3>> triangles;
  std::vector<core::Point> rest;               // each vertex's rest point in the binding's space
  std::vector<std::size_t> bones;              // plan nodes moving the mesh
  std::vector<std::array<float, 6>> binds;     // per bone: rest node frame to the bone's frame
  std::vector<std::array<std::uint8_t, 4>> influences;  // per vertex: index into bones, 255 unused
  std::vector<std::array<float, 4>> weights;            // per vertex
  // The drawn artwork's outline at rest (its evaluated paths, flattened), contours in the
  // binding space: what the conformance check compares with Vecto's drawing.
  std::vector<std::vector<core::Point>> outline;
};

// GAME-033: a sequence slot's pictures. `regions` are the distinct cel images (their `part` is
// the layer's part; center_x/y belong to the first cel showing it); each frame names one, or
// none for a cel that draws nothing, and places it at its own image centre in the node's frame.
struct GameCharacterSequenceFrame final {
  std::optional<std::size_t> region;  // index into GameCharacterSequenceAtlas::regions
  double x{}, y{};
};
struct GameCharacterSequenceAtlas final {
  std::size_t part{};
  std::vector<GameCharacterRegion> regions;
  std::vector<GameCharacterSequenceFrame> frames;  // per cel
  std::size_t shared{};  // cels that reuse an earlier cel's region
};

// GAME-011: the solve data of one Live Mesh binding (runtime/spec/format.md, "SOLV"): the
// meshes Vecto solved at rest, their stiffness, the pin recipe, and where each bone and the
// binding space sit in the character's nodes. Its render meshes are GameCharacterMesh
// entries of the binding without bones.
struct GameCharacterSolve final {
  std::size_t binding{};        // index into GameCharacterPlan::bindings
  std::size_t node{};           // plan node whose carried frame the binding space follows
  core::AffineTransform space;  // the binding space in that frame at rest
  core::PuppetEngine engine{core::PuppetEngine::rigid};
  std::uint32_t refinement{12};
  double influence{1};
  struct Bone final {
    std::size_t node{};           // plan node
    double influence{1}, in_front{};
    core::AffineTransform bind;   // binding space at rest to the bone's frame at rest
  };
  std::vector<Bone> bones;  // in route order
  struct Mesh final {
    std::shared_ptr<const core::PuppetMesh> mesh;
    std::vector<float> stiffness;  // per triangle; empty: none
    std::vector<core::PuppetPinRecipe> pins;  // `bone` indexes `bones`
    std::vector<std::size_t> parts;  // plan parts whose render mesh it moves
  };
  std::vector<Mesh> meshes;  // in Vecto's part order (Combined: one)
};

// GAME-014: one Curve Follow binding (runtime/spec/format.md, "CFOL"): its route as captured at
// Bind, where each Bone's pivot sits in its node and where the binding space sits in the
// character's nodes. Its render meshes are GameCharacterMesh entries of the binding without bones.
struct GameCharacterFollow final {
  std::size_t binding{};        // index into GameCharacterPlan::bindings
  std::size_t node{};           // plan node whose carried frame the binding space follows
  core::AffineTransform space;  // the binding space in that frame at rest
  double start_width{1}, end_width{1}, influence{1};
  struct Bone final {
    std::size_t node{};  // plan node
    core::Point rest;    // captured pivot in the binding space
    double angle{}, length{};  // captured axis angle (radians) and length
    core::Point pivot;   // Vecto's pivot in the node's joint frame
    double bone_length{};  // the Bone's own length (its posed tip)
  };
  std::vector<Bone> bones;         // in route order
  std::vector<std::size_t> parts;  // plan parts whose render mesh it moves
};

// GAME-013: the fitted corrections of one Live Mesh binding (game_character_corrections.hpp).
struct GameCharacterCorrection final {
  std::size_t binding{};  // index into GameCharacterPlan::bindings
  double tolerance{}, drift_max{}, drift_p95{};  // px (document pixels), measured by the runtime on the written data
  bool reached{};        // drift_max is within the tolerance
  std::string problem;   // why not, in a plain sentence; empty when reached
  std::string part;      // where the largest drift is: the part, and the Action and frame
  std::string action;    // empty: a test pose (a joint sweep or a random pose)
  double frame{};
  std::size_t drivers{}, samples{}, bytes{};  // drivers with shapes, their samples, CORR bytes of the binding
  std::size_t pairs{};    // two-driver sets written (one per mesh and pair of joints)
  double single_drift{};  // largest random-pose drift of the one-driver shapes alone, before two-driver grids
  bool rest_order{};     // an Action keys In Front on its Bones, which Corrections do not follow (rest order)
  double seconds{};      // fitting time
};

// GAME-044: an atlas page, and one atlas Size with its pages (runtime/spec/format.md section 21).
struct GameCharacterAtlasPage final {
  std::uint32_t width{}, height{};
  std::vector<std::uint8_t> rgba8;  // atlas convention (straight with edge bleed for Alpha Straight)
};
struct GameCharacterAtlasSize final {
  double factor{1};  // the Size: 0.5, 1 or 2 times Atlas Scale
  double ratio{1};   // its texels per main-Size texel (a power of two)
  std::vector<GameCharacterAtlasPage> pages;  // empty for the main Size (its pages are below)
};

struct GameCharacterAtlas final {
  // The main Size's first page (GAME-044: its further pages are `more_pages`).
  std::uint32_t width{}, height{};
  std::vector<std::uint8_t> rgba8;  // atlas convention, top-down
  std::vector<GameCharacterRegion> regions;
  std::vector<std::size_t> draw_order;  // parts in rest draw order, back to front
  core::Rect rest_bounds{};              // character space
  std::size_t rendered_pixels{};
  double render_ms{};
  std::vector<GameCharacterMesh> meshes;  // GAME-010: parts drawn as meshes
  std::vector<GameCharacterSequenceAtlas> sequences;  // GAME-033: parts drawn as sequences
  std::vector<GameCharacterSolve> solves;  // GAME-011: Live Mesh bindings, in SOLV order
  std::vector<GameCharacterCorrection> corrections;  // GAME-013: filled by the export's fit
  std::vector<GameCharacterFollow> follows;  // GAME-014: Curve Follow bindings, in CFOL order
  // GAME-044: the Sizes written ([0] the main Size, then the others by ascending factor), the
  // main pages after the first, and main texels per texel of the smallest Size (1, 2 or 4).
  std::vector<GameCharacterAtlasSize> sizes{GameCharacterAtlasSize{}};
  std::vector<GameCharacterAtlasPage> more_pages;
  std::uint32_t grid{1};
};

// --- Snapshot, export, writer --------------------------------------------------------
using GameCharacterRasterizer = LottieRasterizer;
// GAME-013/040: where the corrections fit is. `done` of `total` steps over every fitted binding;
// `part` is the binding being fitted (its report row's name); `joint` of `joints` is the joint
// being swept (1-based), 0 outside the joint sweeps.
struct GameCharacterFitProgress final {
  std::size_t done{}, total{};
  std::string part;
  std::size_t joint{}, joints{};
};
using GameCharacterFitReport = std::function<void(const GameCharacterFitProgress&)>;
struct GameCharacterSnapshot final {
  core::Document source;  // the document as captured (sources, settings)
  OutputSnapshot rest;    // the same with base keys, layers and clips removed: the rest pose
  core::Uuid root;
  std::set<std::string> excluded;
  GameCharacterRasterizer rasterizer;
  // GAME-013: told the steps done, the steps in all, the part and the joint while corrections are
  // fitted (worker thread).
  GameCharacterFitReport fit_progress;
  // GAME-040: the Actions as the bake passes left them (merged layers, sampled constraints) and
  // the Actions of retargeted clips (their ID is the clip's); the runtime check plays these.
  std::vector<core::AnimationSource> baked;
  // GAME-044: the snapshots of the Shared Atlas partners (plan.partners), captured with this one;
  // they take this snapshot's rasterizer.
  std::vector<GameCharacterSnapshot> partners;
  // GAME-041: false skips the corrections fit (the Game Preview's own export: Live Mesh data stays).
  bool fit_corrections{true};
  // GAME-041: told Vecto's evaluated scene of the rest pose (empty Action, frame 0) and of every
  // Action frame the runtime check evaluates, with the world-to-character transform (worker thread).
  std::function<void(const std::string& action, double frame, const core::EvaluatedScene&,
                     const core::AffineTransform& world_to_character)>
      scene_sink;
};
// Editor thread. Refuses with std::runtime_error (plain sentence) when not exportable.
[[nodiscard]] GameCharacterSnapshot capture_game_character(const core::EditorServices&, const core::Uuid& root);

// Worker thread: evaluates the rest pose, renders each part alone, trims, packs and
// converts. Rows found while rendering are appended to `plan.rows`.
[[nodiscard]] GameCharacterAtlas build_game_character_atlas(GameCharacterSnapshot&, GameCharacterPlan& plan,
                                                            std::stop_token = {});

// The JSON form (format.md section 5): fixed field order, shortest round-trip numbers.
[[nodiscard]] std::string write_game_character_json(const GameCharacterPlan&, const GameCharacterAtlas&,
                                                    std::string_view atlas_file, std::string_view source_hash);
// PNG bytes of the atlas page, storing the atlas convention values unchanged.
[[nodiscard]] std::vector<std::uint8_t> encode_game_character_atlas(const GameCharacterAtlas&, std::stop_token = {});
// Shortest round-trip decimal text of a finite number; -0 is written as 0.
[[nodiscard]] std::string game_character_number(double);

// GAME-044: one more atlas page file, relative to the JSON file.
struct GameCharacterPageFile final {
  std::string file;
  std::vector<std::uint8_t> png;
};
struct GameCharacterFiles final {
  std::string json;
  std::vector<std::uint8_t> binary;  // GAME-007: `<name>.vchar`, the JSON encoded by the runtime tool library
  std::vector<std::uint8_t> png;
  std::string atlas_file;  // "<name>@<scale>x_0.png": the main Size's first page, relative to the JSON file
  // GAME-044: the main Size's further pages, then every page of the other Sizes, in page order.
  std::vector<GameCharacterPageFile> more_pages;
  // GAME-044: the Shared Atlas partners' files (`<name>.vchar.json`, `<name>.vchar`); the pages
  // above are the shared pages.
  struct Partner final {
    std::string name;
    std::string json;
    std::vector<std::uint8_t> binary;
  };
  std::vector<Partner> partners;
};
// GAME-007: the runtime's pose of the exported binary compared with Vecto's evaluation at
// every frame of every Action and at rest (docs/plans/game-character-runtime.md section 9,
// same-machine tolerance).
struct GameCharacterConformance final {
  bool passed{};
  std::string error;  // the comparison could not run; nothing was compared
  std::size_t poses{}, values{};
  double largest{};  // largest position difference, in units
  double allowed{};  // allowed position difference, in units
  std::string action;  // where the largest difference is; empty: the rest pose
  double frame{};
  std::string element, quantity;
  double largest_linear{};  // largest difference of a rotation/scale matrix entry
  std::size_t failures{};
  std::string first_failure;
  // GAME-010: largest distance between the outline Vecto draws and the outline the game's
  // mesh draws (Weighted mesh attachments), and where; a measure, not a pass/fail value.
  double largest_outline{};
  std::string outline_action;
  double outline_frame{};
  std::string outline_element;
  // GAME-011: Live Mesh solve-mesh coordinates compared bit for bit, and how many differ.
  std::size_t solve_values{}, solve_differences{};
  // GAME-013: render vertices of corrected meshes compared against the drift the file states.
  std::size_t drift_values{};
  double largest_drift{}, drift_limit{};
  // GAME-012: Live Mesh triangle places compared exactly (In Front order), and how many differ.
  std::size_t order_values{}, order_differences{};
  std::size_t order_drift{};  // places the poses drew otherwise from their 32-bit In Front keys (a measure)
  // GAME-022: positions a Path Follow places, compared within the allowed difference plus the
  // path attachment's flattening tolerance.
  std::size_t path_values{};
  double largest_path{}, path_limit{};
};
// The report's last line: "Checked against the runtime: largest difference 0.002 px (frame 14 of walk)."
[[nodiscard]] std::string game_character_conformance_line(const GameCharacterConformance&);
struct GameCharacterExport final {
  GameCharacterPlan plan;
  GameCharacterAtlas atlas;
  std::optional<GameCharacterFiles> files;  // empty when a Refused row blocks
  std::optional<GameCharacterConformance> conformance;  // with the files
  // GAME-044: the Shared Atlas partners exported with it (their files are in `files->partners`).
  std::vector<GameCharacterExport> partners;
  // GAME-041: Vecto's evaluation the runtime check compared with (with the files; empty when the
  // check could not run).
  std::shared_ptr<const vecto_runtime::tools::Reference> reference;
};
// Worker thread: plan, atlas, files and the conformance check. Never writes to disk.
[[nodiscard]] GameCharacterExport export_game_character(GameCharacterSnapshot, std::stop_token = {});
// The binary form of a written JSON form, through the runtime tool library (`vchar convert`).
// Throws std::runtime_error when the runtime rejects it.
[[nodiscard]] std::vector<std::uint8_t> encode_game_character_binary(std::string_view json);
// Which character files an export writes; the atlas is always written. At least one is on.
struct GameCharacterOutputs final {
  bool json{true};
  bool binary{true};
};
// The files in `folder`: `<name>.vchar.json`, `<name>.vchar` and `<name>@<scale>x_0.png`; a
// path is empty when that file is not written. GAME-044: `<scale>` is Atlas Scale times the
// main Size; `sizes` holds the first page of each other Size. How many pages a Size needs is
// known only after rendering: further pages (`_1`, `_2`, ...) are named the same way.
struct GameCharacterDestinations final {
  std::filesystem::path json, binary, atlas;
  std::vector<std::filesystem::path> sizes;  // GAME-044
  // GAME-044: the Shared Atlas partners' `.vchar.json` and `.vchar` files (each when written).
  // With a Shared Atlas the pages are named after it: `<shared atlas>@<scale>x_<n>.png`.
  std::vector<std::filesystem::path> partners;
  // The files known before rendering, in that order.
  [[nodiscard]] std::vector<std::filesystem::path> files() const;
};
[[nodiscard]] GameCharacterDestinations game_character_destinations(const GameCharacterPlan&,
                                                                    const std::filesystem::path& folder,
                                                                    GameCharacterOutputs = {});
// Worker thread: removes `replace` (existing files the user agreed to replace), then
// publishes the atlas pages, the binary and the JSON as new files. Shared by the window and the
// bridge job. GAME-044: further pages of a Size whose first page is in `replace` replace their
// existing files too (and stale further pages of that Size are removed); returns every file
// written, in writing order.
std::vector<std::filesystem::path> publish_game_character(const GameCharacterFiles&, const GameCharacterDestinations&,
                                                          std::span<const std::filesystem::path> replace,
                                                          std::stop_token = {});
// Report text for logs and failures: one line per row.
[[nodiscard]] std::string game_character_report(const GameCharacterPlan&);

}  // namespace vecto::application
