#pragma once
#include "lottie_frame_paths.hpp"
#include "vecto/application/lottie_export.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace vecto::geometry { struct BrushMark; }
namespace vecto::application::lottie_detail {
using namespace core;
inline constexpr std::size_t max_json_bytes = 64 * 1024 * 1024;
void check(std::stop_token);
std::string number(double);
std::string quote(std::string_view);
std::string transform(Point position = {}, Point scale = {1,1}, double rotation = 0,
    double opacity = 1, bool shape = false, std::string_view opacity_property = {}, std::string_view scale_property = {},
    std::string_view rotation_property = {});
std::pair<std::string,std::string> matrix_transforms(const AffineTransform&, bool shape_inner = false,
    std::string_view opacity_property = {});
struct MotionTransform { std::string json; std::size_t stored_keys{}; };
struct ScalarRange { double low{},high{}; };
struct MotionProperty { std::string json; std::size_t keys{}; ScalarRange range{}; bool sampled{}; };
struct GradientAxis { Point start,end; };
struct GradientWarp { GradientAxis axis;Point restore,compensation;double rotation{},aspect{1}; };
struct GradientMapping { std::array<MotionProperty,2> axis,scales,rotations;double aspect{1}; };
struct ShapeData {
  std::string json;
  std::size_t paths{}, keys{}, vertices{}, vertex_keys{}, unreduced_keys{}, unreduced_bytes{};
  Rect bounds;
};
struct GradientPaint {
  std::string json;
  std::optional<AffineTransform> coordinates;
  std::size_t stops{}, keys{};
  double opacity{1};
  bool animated_mapping{},oriented_mapping{},world_motion{};
  // Repeat/Reflect periods expanded into the padded player ramp (1 for Pad).
  int periods{1};
  std::string warp,compensation,warp_inner,compensation_outer;
};
inline bool gradient_material(const EvaluatedAppearanceEntry& entry) {
  return entry.material.type==FillMaterialType::linear_gradient || entry.material.type==FillMaterialType::radial_gradient;
}
ShapeData shapes(const CanonicalPath&, std::stop_token);
// Explicit SDR output treatment matching image delivery: clip per channel in
// sRGB encoding, after any extended linear compositing, and count visible clips.
inline Color lottie_srgb(Color color,LottieCandidate& result) {
  color=color_in_space(color,ColorSpace::srgb);
  if(std::max({-color.red,-color.green,-color.blue,color.red-1,color.green-1,color.blue-1})>.5/255)
    ++result.gamut_clipped_samples;
  return {std::clamp(color.red,0.,1.),std::clamp(color.green,0.,1.),std::clamp(color.blue,0.,1.),color.alpha,ColorSpace::srgb};
}
std::string paint(const EvaluatedAppearanceEntry&, LottieCandidate&, FillRule, const MotionProperty* color = nullptr,
    const MotionProperty* width = nullptr, const GradientPaint* gradient = nullptr, const MotionProperty* opacity = nullptr);
std::string paint_key(const Uuid&, const EvaluatedAppearanceEntry&);
struct AnimatedPaint {
  Uuid owner;
  EvaluatedAppearanceEntry entry;
  const AnimationTrack* color{};
  const AnimationTrack* opacity{};
  std::vector<std::pair<Uuid,const AnimationTrack*>> stops{};
  std::vector<std::pair<Uuid,const AnimationTrack*>> offsets{};
  std::vector<std::pair<std::string,const AnimationTrack*>> mapping{};
  // Discrete spread and mapping-space tracks; each timed gradient window is constant.
  const AnimationTrack* extend{};
  const AnimationTrack* space{};
  const AnimationTrack* interpolation{};  // CPANEL-004 ramp color space
  const AnimationTrack* longest_hue_route{};
};
// Owner-chain transform animation of World-mapped gradients on moving artwork:
// `at` returns the mapping world matrix at a source frame.
struct WorldMotion { std::vector<const AnimationTrack*> tracks; std::function<AffineTransform(double)> at; };
struct AnimatedTrim {
  const GenerateModifierIntent* source{};
  const AnimationTrack* start{};
  const AnimationTrack* end{};
  const AnimationTrack* offset{};
};
// Linear keys fitted on the whole-range occurrence sample grid; one key means constant.
using InstanceKeys=std::vector<std::pair<double,std::vector<double>>>;
// One Cloner/Packing occurrence with shared-compatible geometry. Channels are
// artboard-local (units/degrees); the serializer maps them to composition pixels.
struct InstanceTrack {
  Uuid owner;
  std::string label;
  std::size_t share{};
  InstanceKeys x,y,rotation,scale;
  // sRGB color of the single opaque-equivalent paint over the opaque artboard
  // (linear-light occurrence opacity); empty when the occurrence stays opaque.
  InstanceKeys color;
  Rect bounds;
  // Whole-range bounds of every life of this occurrence's host when it has
  // lifetime events (conservative range/scope bounds); otherwise `bounds`.
  Rect host_bounds;
  std::size_t keys{};
  // Validated decimal places of emitted x, y, rotation, scale (percent) and color.
  std::array<int,5> decimals{15,15,15,15,15};
  // Source-frame [begin, end) of one occurrence life bounded by count/source or
  // Step-jump events (LOTTIE-006); empty when the occurrence spans the range.
  std::optional<std::pair<double,double>> life;
};
// Geometry and normalized opaque paint shared by compatible occurrences.
struct InstanceClass {
  DrawItem item;
  Uuid owner,source;
  std::size_t members{};
  Rect local;
  bool shared{},emitted{};
  std::size_t shared_bytes{},unshared_bytes{};
  std::string asset;
};
// LOTTIE-005 native Lottie Repeater (`rp`) for one static host. Relative to its first
// copy, copy i is translate(i*step) after rotation by i*rotation and uniform scale^i about
// `anchor` (layer-local units): the non-compounding form both qualified players apply.
struct InstanceRepeater {
  std::vector<std::size_t> members; // plan.instances in paint order; members[0] carries the layer
  std::vector<std::string> keys;    // their instance keys (emission is restored if not chosen)
  Point step,anchor;
  double rotation{},scale{1},error{};
  bool emitted{};
  std::size_t bytes{},shared_bytes{},unshared_bytes{};
};
std::string instance_key(const DrawItem&);
// LOTTIE-007: one image layer — an existing source image (owner-local rectangle)
// or a chosen static raster of an isolated effect scope (bind-pose world region).
struct AppearanceImage {
  Uuid owner;
  std::size_t begin{}, end{};
  std::optional<std::size_t> scope;
  bool raster{};
  // Source images keep their content key for asset reuse; rasters are unique.
  std::string key;
  std::shared_ptr<const ImagePixels> source;
  LottieRaster pixels;
  // Image: owner-local rectangle. Raster: bind-pose world region and the owner's
  // bind-pose world matrix (translation-only motion maps it exactly).
  Rect rect;
  AffineTransform bind;
  // Whole-range artboard bounds (conservative), for backdrop qualification.
  Rect range;
  // Fractional alpha composites differently in players (sRGB) than in Vecto
  // (linear); such pixels are flattened over the qualified opaque artboard.
  bool soft_alpha{}, flatten{};
};
bool outlined_stroke(const EvaluatedAppearanceEntry&);
// LOTTIE-007: a brush stroke whose opaque Final marks become filled outlines, or why not.
std::string brush_outline_problem(const EvaluatedAppearanceEntry&);
bool brush_outline(const EvaluatedAppearanceEntry&);
bool raster_effects(const std::vector<EvaluatedStyleProgram>&);
// Native Lottie Gaussian Blur (`ef` ty 29) of one single-color item; players and Vecto
// both blur in the shape's local units, so Blurriness = radius / lottie_blur_sigma.
inline constexpr double lottie_blur_sigma=.3;
struct NativeBlur { MotionProperty blurriness; Color color; bool animated{}; };
// LOTTIE-006: one time-bounded shape layer, visible over [begin, end) source frames.
struct TopologySpan { double begin{}, end{}; FillRule rule{}; ShapeData shape; };
struct Planner {
  Planner(const Document& source, LottieCandidate& candidate, std::stop_token cancel)
      : document(source), result(candidate), stop(std::move(cancel)) {}
  const Document& document;
  LottieCandidate& result;
  std::stop_token stop;
  LottieTolerances tolerances{lottie_tolerances(result.quality)};
  std::unordered_map<std::string,std::size_t> rows;
  std::unordered_map<std::string,bool> dependencies;
  std::unordered_map<std::string,std::vector<MotionTransform>> motion;
  std::unordered_map<std::string,std::array<ScalarRange,7>> motion_bounds;
  std::unordered_set<std::string> accepted_tracks;
  std::unordered_set<std::string> sampled_motion;
  std::vector<const AnimationTrack*> paint_tracks;
  std::unordered_map<std::string,AnimatedPaint> paint_sources;
  std::unordered_map<std::string,double> paint_backdrops;
  std::unordered_map<std::string,MotionProperty> paint_colors;
  std::unordered_map<std::string,MotionProperty> stroke_widths;
  std::unordered_map<std::string,MotionProperty> paint_widths;
  const Document* potential{};
  std::unordered_map<std::string,const AnimationTrack*> visibility_tracks;
  std::unordered_map<std::string,MotionProperty> visibility_opacities;
  std::unordered_map<std::string,AnimatedTrim> trim_sources;
  std::unordered_map<std::string,MotionProperty> trims;
  std::unordered_map<std::string,std::vector<const AnimationTrack*>> deformations;
  std::unordered_map<const CanonicalPath*,ShapeData> animated_shapes;
  // Cloner/Packing hosts whose Field/Effector/own animation is represented by
  // whole-range occurrence samples, and every owner those samples account for.
  std::unordered_map<std::string,std::vector<Uuid>> instance_hosts;
  std::unordered_set<std::string> sampled_owners;
  std::vector<InstanceTrack> instances;
  std::vector<InstanceClass> instance_classes;
  std::unordered_map<std::string,std::size_t> instance_lookup;
  // Occurrence layers emitted at a base draw item, in paint order. A host with
  // lifetime events emits all its lives at its first base item.
  std::unordered_map<std::string,std::vector<std::size_t>> instance_emission;
  std::unordered_map<std::size_t,InstanceRepeater> instance_repeaters; // by first member
  // Outermost Booleans whose moving operands are event-sampled, and the
  // time-bounded spans that replace their result geometry (LOTTIE-006).
  std::unordered_map<std::string,std::vector<const AnimationTrack*>> topology_sources;
  std::unordered_map<const CanonicalPath*,std::vector<TopologySpan>> topology_spans;
  // Shared bounded FPS-held Final output for modifiers and live simulation participants.
  std::unordered_map<std::string,FramePaths> frame_paths;
  // LOTTIE-007 image layers, keyed by the scene item or paint scope they replace.
  LottieRasterizer rasterizer;
  // Recipe raster resolution per row (source id): pixels per composition pixel.
  std::map<std::string,int> raster_density;
  // Recipe exclusions (source ids); see excluded_output().
  std::set<std::string> excluded;
  // Branch-scoped selective reconversion (lottie_reuse.hpp): the previous analysis'
  // work, the top-level branches allowed to reuse it and this analysis' record.
  const LottieReuse* previous{};
  std::unordered_set<std::string> unchanged;
  std::shared_ptr<LottieReuse> record;
  AppearanceProbeRenderer appearance_probe;
  std::vector<AppearanceImage> images;
  std::unordered_map<std::size_t,std::size_t> image_items, image_scopes;
  std::unordered_map<std::string,std::size_t> asset_lookup;
  // LOTTIE-003 timed gradient events per paint key: bracketed (left, right) source
  // frames where stop order, hue route, spread or mapping space changes. The
  // serializer emits one time-bounded layer per constant window; gradient samplers
  // use `gradient_window` ([window start, last pre-event time]) while one is emitted.
  std::unordered_map<std::string,std::vector<std::pair<double,double>>> gradient_events;
  std::optional<std::pair<double,double>> gradient_window;
  // Compositing (lottie_compositing.cpp): keyed object/group opacity by owner, true-alpha
  // paints and their keyed `o`, native layer blend modes by paint scope, keyed blur
  // Blurriness by effect id and qualified native blurs by scene item.
  std::unordered_map<std::string,MotionProperty> node_opacities, paint_opacities, blur_radii;
  std::unordered_set<std::string> alpha_paints, native_scopes;
  std::unordered_map<std::size_t,int> scope_blends;
  std::unordered_map<std::size_t,NativeBlur> native_blurs;
  double range_start() const {return gradient_window?gradient_window->first:double(result.source_start);}
  double range_end() const {return gradient_window?gradient_window->second:double(result.source_end)+1;}
  const InstanceTrack* instance(const DrawItem&) const;
  const std::vector<std::size_t>* instance_layers(const DrawItem&) const;
  std::size_t row(const Uuid&);
  void block(const Uuid&, std::string);
  void scan();
  void include(const Uuid&, bool consumed = false);
  void inspect(const EvaluatedScene&);
  bool moves(const Uuid&) const;
  bool reusable_branch(const Uuid&) const;
  // An excluded row or a descendant of one: its own contribution is not emitted,
  // while consumers that read it as a source still include it.
  bool excluded_output(const Uuid&) const;
  // Id of the top-level artboard child that contains a node.
  std::string branch_of(const Uuid&) const;
};
void prepare_animation(Planner&, OutputSnapshot&);
void prepare_visibility(Planner&, OutputSnapshot&);
void qualify_visibility(Planner&);
void convert_visibility(Planner&, const EvaluatedScene&);
void prepare_trim(Planner&, OutputSnapshot&);
void convert_trim(Planner&, EvaluatedScene&);
void prepare_deformations(Planner&, OutputSnapshot&);
void convert_deformations(Planner&, EvaluatedScene&);
void prepare_instances(Planner&);
void convert_instances(Planner&, OutputSnapshot&, EvaluatedScene&);
void prepare_topology(Planner&);
void bind_topology(Planner&, EvaluatedScene&);
bool resolve_boolean_result_paint(const Document&, DrawItem&, std::string& reason);
void convert_topology(Planner&, OutputSnapshot&, EvaluatedScene&);
void prepare_paint_animation(Planner&, OutputSnapshot&);
void bind_paint_animation(Planner&, EvaluatedScene&);
void convert_paint_animation(Planner&, const EvaluatedScene&);
std::string gradient_problem(const Planner&, const DrawItem&, const EvaluatedAppearanceEntry&);
// `geometry` bounds the painted path in its own coordinates (Repeat/Reflect extent).
GradientPaint gradient_paint(Planner&, const Uuid&, const EvaluatedAppearanceEntry&, Color background, Rect geometry);
std::optional<WorldMotion> world_motion(const Planner&, const Uuid& owner, const AffineTransform& bind_world);
void prepare_gradient_events(Planner&);
// Shared LOTTIE-006/003 event location on a quarter-frame grid plus authored key/feature
// times (`knots`) and their left limits. `differs` bisects a state change to 2^-14 frame;
// `jump` qualifies a change across a knot's left limit. Returns (left, right) brackets.
std::vector<std::pair<double,double>> locate_lottie_events(Planner&, const std::set<double>& knots, double start,
    double end, const std::function<bool(double,double)>& differs, const std::function<bool(double,double)>& jump,
    const std::string& budget);
AffineTransform gradient_coordinates(const EvaluatedAppearanceEntry&);
bool circular_gradient_coordinates(const AffineTransform&);
GradientMapping gradient_mapping(Planner&, const AnimatedPaint&, double extent,
    std::optional<AffineTransform>& coordinates, const WorldMotion* world = nullptr);
std::array<MotionProperty,2> sampled_gradient_axis(Planner&, const std::vector<const AnimationTrack*>&,
    const std::function<GradientAxis(double)>&, Rect bounds, double extent, double pixels_per_unit, bool radial,
    const std::set<double>& events);
GradientMapping sampled_gradient_warp(Planner&, const std::vector<const AnimationTrack*>&,
    const std::function<GradientWarp(double)>&, Rect bounds, double extent, double pixels_per_unit,
    const std::set<double>& events);
MotionProperty sampled_color_property(Planner&, const std::vector<const AnimationTrack*>&,
    const std::function<Color(double)>&);
MotionProperty sampled_color_array_property(Planner&, const std::vector<const AnimationTrack*>&,
    const std::function<std::vector<Color>(double)>&,
    const std::function<std::string(const std::vector<Color>&)>&, const std::set<double>& events = {});
void animation_event_times(const AnimationTrack&, double start, double end, std::set<double>&, std::stop_token);
MotionProperty motion_property(Planner&, const AnimationTrack*, double base, double factor = 1, int axis = 0);
using GradientScalarCurve = std::vector<std::array<Point,4>>;
ScalarRange gradient_scalar_events(Planner&, const AnimationTrack&, std::set<double>&, bool unit_interval,
    GradientScalarCurve* curve = nullptr, double maximum_span = .04);
// Players composite sRGB-encoded values, Vecto linear light: maximum encoded channel
// difference (0..1) of one alpha blend, of every alpha in (0, 1), or of a blend mode.
std::optional<int> lottie_blend_code(BlendMode);
double alpha_blend_error(Color source, double alpha, Color backdrop);
double soft_alpha_error(Color source, Color backdrop);
double blend_mode_error(BlendMode, Color source, Color backdrop);
void prepare_compositing(Planner&, OutputSnapshot&);
std::string blur_effect_json(const MotionProperty& blurriness);
void expand_scopes(EvaluatedScene&, std::stop_token);
void convert_opacity(Planner&, EvaluatedScene&);
void serialize(Planner&, const EvaluatedScene&);
bool in_subtree(const Document&, const Uuid& node, const Uuid& root);
void isolate_lottie_scene(Planner&, EvaluatedScene&);
// Keeps the scene items `keep` accepts and the paint scopes that still contain one.
void keep_lottie_items(EvaluatedScene&, const std::function<bool(const DrawItem&)>& keep, std::stop_token);
bool excluded_by(const Document&, const std::set<std::string>& excluded, const Uuid&);
// Explains excluded rows after analysis; a consumed source that still blocks says why.
void describe_exclusions(Planner&);
void bound_lottie_scope(Planner&, const EvaluatedScene&);
// Conservative artboard-local bounds over the whole exported range.
Rect lottie_range_bounds(const Planner&, const DrawItem&);
// Whole-range bounds of an owner-local rectangle under the owner's animated chain.
Rect lottie_range_rect(const Planner&, const Uuid& owner, Rect local);
// LOTTIE-007: qualify (always) and prepare (only when nothing is blocked) image
// layers, rasterized effect scopes and variable-width outlines.
void qualify_appearance(Planner&, const EvaluatedScene&);
void convert_appearance(Planner&, const EvaluatedScene&);
// Filled nonzero outline of a qualified variable-width stroke, in owner-local units.
CanonicalPath stroke_outline(const EvaluatedAppearanceEntry&, double device_scale, std::stop_token);
// One evaluated brush mark as its filled polygon path, in owner-local units.
CanonicalPath brush_mark_outline(const geometry::BrushMark&, std::stop_token);
// Registers (or reuses) the PNG asset of an image layer; returns its asset id.
std::string image_asset(Planner&, AppearanceImage&, Color background);
std::string asset_json(const LottieAsset&, LottieAssetDelivery);
} // namespace vecto::application::lottie_detail
