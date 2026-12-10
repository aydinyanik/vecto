#include "particle_section_controls.hpp"
#include <utility>
#include <array>
#include "vecto/core/creation_commands.hpp"
#include <QtWidgets/QToolButton>
#include <QtWidgets/QMenu>
#include "vecto/core/property_definitions.hpp"
#include <QtWidgets/QLabel>
#include "attribute_help.hpp"
#include "menu_button.hpp"
#include "../field_menu_command.hpp"
#include "collapsible_attribute_section.hpp"
#include "node_profile_tabs.hpp"
#include "object_field_controls.hpp"
#include "particle_cache_strip.hpp"
#include "particle_life_gradient_controls.hpp"
#include "vecto/core/particles_3d.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/surface_material.hpp"
#include "vecto/core/property_commands.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <span>

namespace vecto::ui::windows {
namespace {
using Section=ParticleSectionControls::Section;
// Related values share a row (the shared inspector layout language); a second ID
// pairs only with a numeric first.
struct Row final { std::string_view first, second{}; };
struct Group final { std::string_view title; std::span<const Row> rows; };
constexpr Row shape_rows[]{{"particles3d.emitter_shape"},{core::kParticle3DEventSource},{core::kParticle3DSpawnCondition},
    {core::kParticle3DEmitterSource},{core::kParticle3DImageWeight},{core::kParticle3DObjectEmit},{core::kParticle3DObjectFill},{"particles3d.object_spacing"},{core::kParticle3DInheritColor},{"particles3d.emit_from"},
    {core::kParticle3DDistribution},{"particles3d.spacing","particles3d.spacing_jitter"},{"particles3d.radius"},
    {"particles3d.width","particles3d.height"},{"particles3d.depth"}};
constexpr Row birth_rows[]{{"particles3d.emission"},{"particles3d.rate"},{"particles3d.burst_count","particles3d.burst_interval"},
    {"particles3d.emission_start","particles3d.emission_end"},{"particles3d.lifetime","particles3d.lifetime_variation"},{"particles3d.seed"}};
constexpr Row velocity_rows[]{{"particles3d.direction"},{"particles3d.speed","particles3d.speed_variation"},
    {"particles3d.spread","particles3d.inherit_velocity"},{"particles3d.rotation_variation"},{"particles3d.branches"},
    {"particles3d.branch_angle","particles3d.branch_angle_variation"},{"particles3d.branch_roll","particles3d.branch_roll_variation"}};
constexpr Row override_rows[]{{"particles3d.override_appearance"}};
constexpr Row look_rows[]{{"particles3d.look_shape"},{"particles3d.sprite_pick","particles3d.sprite_seed"},{"particles3d.look_blend"},{"particles3d.look_size","particles3d.size_variation"},
    {"particles3d.streak_length","particles3d.streak_max_length"},
    {"particles3d.look_color"},{"particles3d.hue_variation"},{"particles3d.look_opacity","particles3d.opacity_variation"},
    {"particles3d.look_intensity"}};
constexpr Row lighting_rows[]{{"particles3d.light_response"},{"particles3d.roundness","particles3d.translucency"},
    {core::kParticle3DCastShadows},{core::kParticle3DReceiveShadows},{"particles3d.shadow_density"}};
constexpr Row blur_rows[]{{"particles3d.motion_blur"},{"particles3d.shutter"},{"particles3d.shutter_angle","particles3d.shutter_phase"}};
constexpr Row visibility_rows[]{{"particles3d.visibility"},{"particles3d.near_vanish","particles3d.near_fade"},
    {"particles3d.far_fade","particles3d.far_vanish"}};
constexpr Row fog_rows[]{{"particles3d.fog"},{"particles3d.fog_color"},{"particles3d.fog_near","particles3d.fog_far"},{"particles3d.fog_amount"}};
constexpr Row output_rows[]{{"particles3d.output_samples"}};
constexpr Row cache_rows[]{{core::kParticle3DCache},{core::kParticle3DCacheRetime},{"particles3d.cache_speed","particles3d.cache_offset"},
    {"particles3d.cache_frame"},{core::kParticle3DCacheOutside}};
constexpr Row surface_rows[]{{"particles3d.soft_intersection"}};
constexpr Row collider_rows[]{{"particles3d.collide_shape"},{"particles3d.collide_side"},{"particles3d.collide_radius"},
    {"particles3d.collide_width","particles3d.collide_height"},{"particles3d.collide_depth"}};
constexpr Row response_rows[]{{"particles3d.collision"},{"particles3d.bounce","particles3d.friction"}};
constexpr Row speed_rows[]{{"particles3d.speed_mode"},{"particles3d.speed_minimum","particles3d.speed_maximum"},
    {"particles3d.speed_target"},{"particles3d.speed_scale"}};
constexpr Row kill_rows[]{{"particles3d.kill_mode"},{"particles3d.kill_rate"},{"particles3d.kill_age"},{"particles3d.kill_collisions"},{"particles3d.kill_minimum","particles3d.kill_maximum"},
    {"particles3d.kill_shape"},{"particles3d.kill_side"},{"particles3d.kill_radius"},{"particles3d.kill_width","particles3d.kill_height"},
    {"particles3d.kill_depth"}};
constexpr Row spin_rows[]{{"particles3d.spin_axis"},{"particles3d.spin_rate","particles3d.spin_variation"}};
constexpr Row align_rows[]{{"particles3d.align_axis"},{"particles3d.align_strength"}};
constexpr Row follow_rows[]{{"particles3d.follow_speed","particles3d.follow_strength"},
    {"particles3d.follow_radius","particles3d.follow_range"},{"particles3d.follow_end"}};
constexpr Row sprite_rows[]{{"particles3d.sprite_timing"}};
constexpr Row trail_rows[]{{"particles3d.trail_length","particles3d.trail_points"},{"particles3d.trail_width"},
    {"particles3d.trail_opacity","particles3d.trail_intensity"},{"particles3d.trail_blend"},{"particles3d.trail_color_mode"}};
constexpr Row repel_rows[]{{"particles3d.repel_radius","particles3d.repel_strength"}};
constexpr Row flock_rows[]{{"particles3d.flock_radius"},{"particles3d.flock_separation","particles3d.flock_cohesion"},
    {"particles3d.flock_alignment"}};
constexpr Row neighbour_rows[]{{"particles3d.neighbours"},{"particles3d.neighbour_mode"}};
constexpr Group emitter_groups[]{{"Shape",shape_rows},{"Birth",birth_rows},{"Velocity",velocity_rows}};
constexpr Group appearance_groups[]{{"",override_rows},{"Look",look_rows},{"Lighting",lighting_rows}};
constexpr Group render_groups[]{{"Motion Blur",blur_rows},{"Visibility",visibility_rows},{"Depth Fog",fog_rows},{"3D Layer Surfaces",surface_rows},{"Output",output_rows},
    {"Cache",cache_rows}};
constexpr Group collide_groups[]{{"Collider",collider_rows},{"Response",response_rows}};
constexpr Group speed_groups[]{{"Speed",speed_rows}};
constexpr Group kill_groups[]{{"Kill",kill_rows}};
constexpr Group spin_groups[]{{"Spin",spin_rows}};
constexpr Group align_groups[]{{"Align",align_rows}};
constexpr Group follow_groups[]{{"Follow Path",follow_rows}};
constexpr Group sprite_groups[]{{"Frames",sprite_rows}};
constexpr Group trail_groups[]{{"Trail",trail_rows}};
constexpr Group repel_groups[]{{"Repel",repel_rows},{"Neighbours",neighbour_rows}};
constexpr Group flock_groups[]{{"Flock",flock_rows},{"Neighbours",neighbour_rows}};
constexpr Row test_rows[]{{core::kParticle3DConditionProperty},{core::kParticle3DConditionExtract},{core::kParticle3DConditionComparison},
    {"particles3d.condition_value","particles3d.condition_value_2"},{"particles3d.condition_tolerance"}};
constexpr Row combine_rows[]{{core::kParticle3DConditionCombine},{core::kParticle3DConditionBypass}};
constexpr Row chance_rows[]{{"particles3d.condition_chance","particles3d.condition_seed"}};
constexpr Group condition_groups[]{{"Test",test_rows},{"Combine",combine_rows},{"Chance",chance_rows}};
constexpr Row change_rows[]{{core::kParticle3DChangeTarget}};
constexpr Group change_groups[]{{"Change Group",change_rows}};
constexpr Row grid_segment_rows[]{{core::kParticle3DGridChange},{"particles3d.grid_distance"},{"particles3d.grid_time"},
    {"particles3d.grid_variation","particles3d.grid_seed"}};
constexpr Row grid_turn_rows[]{{core::kParticle3DGridPlane},{core::kParticle3DGridTurn},
    {"particles3d.grid_heading","particles3d.grid_heading_variation"},{"particles3d.grid_heading_chance"},
    {"particles3d.grid_pitch","particles3d.grid_pitch_variation"},{"particles3d.grid_pitch_chance"},
    {"particles3d.grid_constrain"}};
constexpr Row grid_lattice_rows[]{{core::kParticle3DGridSnap},{"particles3d.grid_cell"}};
constexpr Group grid_flow_groups[]{{"Segments",grid_segment_rows},{"Turns",grid_turn_rows},{"Lattice",grid_lattice_rows}};
constexpr Row avoid_detection_rows[]{{"particles3d.avoid_distance","particles3d.avoid_variation"}};
constexpr Row avoid_trail_rows[]{{core::kParticle3DAvoidTrails},{"particles3d.avoid_thickness"},{core::kParticle3DAvoidOwn}};
// The Objects list has no descriptor: its row is built by the shared object list control.
constexpr Row avoid_object_rows[]{{core::kParticle3DAvoidObjectsPrefix},{"particles3d.avoid_margin","particles3d.avoid_resolution"}};
constexpr Row avoid_response_rows[]{{core::kParticle3DAvoidResponse},{"particles3d.avoid_turn_angle"},
    {"particles3d.avoid_tries","particles3d.avoid_seed"},{core::kParticle3DAvoidBlocked}};
constexpr Row connect_search_rows[]{{"particles3d.connect_distance","particles3d.connect_min_distance"},
    {"particles3d.connect_maximum"}};
constexpr Row connect_line_rows[]{{"particles3d.connect_width"},{"particles3d.connect_opacity","particles3d.connect_intensity"},
    {core::kParticle3DConnectBlend},{core::kParticle3DConnectColor},{core::kParticle3DConnectLineColor},
    {core::kParticle3DConnectFade},{"particles3d.connect_fade_start"}};
constexpr Group connect_groups[]{{"Connections",connect_search_rows},{"Lines",connect_line_rows}};
constexpr Row kaleidoscope_mirror_rows[]{{core::kParticle3DKaleidoscopeMirrorX},{core::kParticle3DKaleidoscopeMirrorY},
    {core::kParticle3DKaleidoscopeMirrorZ}};
constexpr Row kaleidoscope_radial_rows[]{{core::kParticle3DKaleidoscopeRadial},{core::kParticle3DKaleidoscopeAxis},
    {"particles3d.kaleidoscope_sectors"},
    {core::kParticle3DKaleidoscopeAlternate}};
constexpr Group kaleidoscope_groups[]{{"Mirror",kaleidoscope_mirror_rows},{"Radial",kaleidoscope_radial_rows}};
constexpr Group avoid_groups[]{{"Detection",avoid_detection_rows},{"Trails",avoid_trail_rows},{"Objects",avoid_object_rows},
    {"Response",avoid_response_rows}};
// The Surfaces list is built by the shared object list control too.
constexpr Row surface_object_rows[]{{core::kParticle3DSurfaceObjectsPrefix},{"particles3d.surface_resolution"}};
constexpr Row surface_capture_rows[]{{"particles3d.surface_distance"},{"particles3d.surface_pull","particles3d.surface_pull_variation"}};
constexpr Row surface_offset_rows[]{{"particles3d.surface_offset","particles3d.surface_offset_variation"}};
constexpr Row surface_motion_rows[]{{"particles3d.surface_friction"},{core::kParticle3DSurfaceMovement},{"particles3d.surface_seed"}};
constexpr Row surface_separation_rows[]{{core::kParticle3DSurfaceSeparate},
    {"particles3d.surface_adhesion","particles3d.surface_adhesion_variation"}};
constexpr Group surface_follow_groups[]{{"Surfaces",surface_object_rows},{"Capture",surface_capture_rows},
    {"Offset",surface_offset_rows},{"Motion",surface_motion_rows},{"Separation",surface_separation_rows}};
// The Objects list is built by the shared object list control too.
constexpr Row form_target_rows[]{{core::kParticle3DFormOperation},{core::kParticle3DFormObjectsPrefix},
    {core::kParticle3DFormDistribution},{"particles3d.form_offset","particles3d.form_offset_variation"},{"particles3d.form_seed"}};
constexpr Row form_align_rows[]{{core::kParticle3DFormAlign},{"particles3d.form_align_distance"},
    {"particles3d.form_align_strength"}};
constexpr Row form_approach_rows[]{{core::kParticle3DFormApproach},{"particles3d.form_time","particles3d.form_time_variation"},
    {"particles3d.form_min_speed"},{core::kParticle3DFormBraking},{"particles3d.form_brake_distance"},{"particles3d.form_strength"}};
constexpr Row form_arrival_rows[]{{core::kParticle3DFormArrival},{"particles3d.form_tolerance"}};
constexpr Row form_color_rows[]{{"particles3d.form_color"}};
constexpr Group form_groups[]{{"Target",form_target_rows},{"Approach",form_approach_rows},{"Arrival",form_arrival_rows},
    {"Align",form_align_rows},{"Color",form_color_rows}};
std::span<const Group> groups_of(Section section) {
  switch(section) {
    case Section::emitter: return emitter_groups;
    case Section::appearance: return appearance_groups;
    case Section::render: return render_groups;
    case Section::collide: return collide_groups;
    case Section::speed: return speed_groups;
    case Section::kill: return kill_groups;
    case Section::spin: return spin_groups;
    case Section::align: return align_groups;
    case Section::follow: return follow_groups;
    case Section::sprite: return sprite_groups;
    case Section::trail: return trail_groups;
    case Section::repel: return repel_groups;
    case Section::flock: return flock_groups;
    case Section::condition: return condition_groups;
    case Section::change_group: return change_groups;
    case Section::grid_flow: return grid_flow_groups;
    case Section::avoid: return avoid_groups;
    case Section::surface_follow: return surface_follow_groups;
    case Section::form: return form_groups;
    case Section::connect: return connect_groups;
    case Section::kaleidoscope: return kaleidoscope_groups;
  }
  return {};
}
std::optional<core::PropertyValue> particle_default(std::string_view id) {
  const core::Particle3DIntent defaults;
  const auto text=[](const auto& names,auto value){return std::string(names[std::size_t(value)]);};
  if(id==core::kParticle3DBlend)return text(core::kParticle3DBlends,defaults.look_blend);
  if(id==core::kParticle3DShape)return text(core::kParticle3DShapes,defaults.look_shape);
  if(id==core::kParticle3DSpritePick)return text(core::kParticle3DSpritePicks,defaults.sprite_pick);
  if(id==core::kParticle3DEmitterShape)return text(core::kParticle3DEmitterShapes,defaults.emitter_shape);
  if(id==core::kParticle3DEmitFrom)return text(core::kParticle3DEmitFroms,defaults.emit_from);
  if(id==core::kParticle3DDistribution)return text(core::kParticle3DDistributions,defaults.distribution);
  if(id==core::kParticle3DDirection)return text(core::kParticle3DDirections,defaults.direction);
  if(id==core::kParticle3DImageWeight)return text(core::kParticle3DImageWeights,defaults.image_weight);
  if(id==core::kParticle3DObjectEmit)return text(core::kParticle3DObjectEmits,defaults.object_emit);
  if(id==core::kParticle3DObjectFill)return text(core::kParticle3DObjectFills,defaults.object_fill);
  if(id==core::kParticle3DEmission)return text(core::kParticle3DEmissions,defaults.emission);
  if(id==core::kParticle3DShutter)return text(core::kParticle3DShutters,defaults.shutter);
  if(id==core::kParticle3DColliderShape)return text(core::kParticle3DColliderShapes,defaults.collide_shape);
  if(id==core::kParticle3DCollideSide)return text(core::kParticle3DCollideSides,defaults.collide_side);
  if(id==core::kParticle3DCollision)return text(core::kParticle3DCollisions,defaults.collision);
  if(id==core::kParticle3DSpeedMode)return text(core::kParticle3DSpeedModes,defaults.speed_mode);
  if(id==core::kParticle3DKillMode)return text(core::kParticle3DKillModes,defaults.kill_mode);
  if(id==core::kParticle3DKillShape)return text(core::kParticle3DColliderShapes,defaults.kill_shape);
  if(id==core::kParticle3DKillSide)return text(core::kParticle3DCollideSides,defaults.kill_side);
  if(id==core::kParticle3DSpinAxis)return text(core::kParticle3DSpinAxes,defaults.spin_axis);
  if(id==core::kParticle3DAlignAxis)return text(core::kParticle3DAlignAxes,defaults.align_axis);
  if(id==core::kParticle3DFollowEnd)return text(core::kParticle3DFollowEnds,defaults.follow_end);
  if(id==core::kParticle3DSpriteTiming)return text(core::kParticle3DSpriteTimings,defaults.sprite_timing);
  if(id==core::kParticle3DTrailBlend)return text(core::kParticle3DBlends,defaults.trail_blend);
  if(id==core::kParticle3DTrailColor)return text(core::kParticle3DTrailColors,defaults.trail_color);
  if(id==core::kParticle3DNeighbourMode)return text(core::kParticle3DNeighbourModes,defaults.neighbour_mode);
  if(id==core::kParticle3DNeighbours)return text(core::kParticle3DNeighbourScopes,defaults.neighbours);
  if(id==core::kParticle3DConditionProperty)return text(core::kParticle3DConditionProperties,defaults.condition_property);
  if(id==core::kParticle3DConditionExtract)return text(core::kParticle3DExtracts,defaults.condition_extract);
  if(id==core::kParticle3DConditionComparison)return text(core::kParticle3DComparisons,defaults.condition_comparison);
  if(id==core::kParticle3DConditionCombine)return text(core::kParticle3DCombines,defaults.condition_combine);
  if(id==core::kParticle3DConditionBypass)return defaults.condition_bypass;
  if(id==core::kParticle3DGridChange)return text(core::kParticle3DGridChanges,defaults.grid_change);
  if(id==core::kParticle3DGridPlane)return text(core::kParticle3DGridPlanes,defaults.grid_plane);
  if(id==core::kParticle3DGridTurn)return text(core::kParticle3DGridTurns,defaults.grid_turn);
  if(id==core::kParticle3DGridSnap)return defaults.grid_snap;
  if(id==core::kParticle3DAvoidResponse)return text(core::kParticle3DAvoidResponses,defaults.avoid_response);
  if(id==core::kParticle3DAvoidBlocked)return text(core::kParticle3DAvoidBlockedModes,defaults.avoid_blocked);
  if(id==core::kParticle3DAvoidOwn)return defaults.avoid_own;
  if(id==core::kParticle3DAvoidTrails)return defaults.avoid_trails;
  if(id==core::kParticle3DSurfaceMovement)return defaults.surface_movement;
  if(id==core::kParticle3DSurfaceSeparate)return defaults.surface_separate;
  if(id==core::kParticle3DFormOperation)return text(core::kParticle3DFormOperations,defaults.form_operation);
  if(id==core::kParticle3DFormDistribution)return text(core::kParticle3DFormDistributions,defaults.form_distribution);
  if(id==core::kParticle3DFormApproach)return text(core::kParticle3DFormApproaches,defaults.form_approach);
  if(id==core::kParticle3DFormArrival)return text(core::kParticle3DFormArrivals,defaults.form_arrival);
  if(id==core::kParticle3DFormBraking)return defaults.form_braking;
  if(id==core::kParticle3DFormAlign)return defaults.form_align;
  if(id==core::kParticle3DConnectBlend)return text(core::kParticle3DBlends,defaults.connect_blend);
  if(id==core::kParticle3DConnectColor)return text(core::kParticle3DConnectColors,defaults.connect_color_mode);
  if(id==core::kParticle3DConnectLineColor)return defaults.connect_color;
  if(id==core::kParticle3DConnectFade)return defaults.connect_fade;
  if(id==core::kParticle3DKaleidoscopeMirrorX)return text(core::kParticle3DKaleidoscopeMirrors,defaults.kaleidoscope_mirror[0]);
  if(id==core::kParticle3DKaleidoscopeMirrorY)return text(core::kParticle3DKaleidoscopeMirrors,defaults.kaleidoscope_mirror[1]);
  if(id==core::kParticle3DKaleidoscopeMirrorZ)return text(core::kParticle3DKaleidoscopeMirrors,defaults.kaleidoscope_mirror[2]);
  if(id==core::kParticle3DKaleidoscopeRadial)return text(core::kParticle3DKaleidoscopeRadials,defaults.kaleidoscope_radial);
  if(id==core::kParticle3DKaleidoscopeAxis)return text(core::kParticle3DKaleidoscopeAxes,defaults.kaleidoscope_axis);
  if(id==core::kParticle3DKaleidoscopeAlternate)return defaults.kaleidoscope_alternate;
  if(id==core::kParticle3DChangeTarget || id==core::kParticle3DEventSource || id==core::kParticle3DSpawnCondition ||
      id==core::kParticle3DEmitterSource)return std::string{};
  if(id==core::kParticle3DInheritColor)return defaults.inherit_color;
  if(id==core::kParticle3DVisibility)return defaults.visibility;
  if(id==core::kParticle3DMotionBlur)return defaults.motion_blur;
  if(id==core::kParticle3DOverrideAppearance)return defaults.override_appearance;
  if(id==core::kParticle3DCastShadows)return defaults.cast_shadows;
  if(id==core::kParticle3DReceiveShadows)return defaults.receive_shadows;
  if(id==core::kParticle3DColor)return defaults.look_color;
  if(id==core::kParticle3DFog)return defaults.fog;
  if(id==core::kParticle3DFogColor)return defaults.fog_color;
  if(id==core::kParticle3DCache)return defaults.cache;
  if(id==core::kParticle3DCacheRetime)return text(core::kParticle3DCacheRetimes,defaults.cache_retime);
  if(id==core::kParticle3DCacheOutside)return text(core::kParticle3DCacheOutsides,defaults.cache_outside);
  for(const auto& spec:core::kParticle3DNumbers)if(spec.id==id)return defaults.*spec.member;
  return std::nullopt;
}
QString section_name(Section section) {
  return section==Section::emitter?QStringLiteral("ParticleEmitter"):section==Section::render?QStringLiteral("ParticleRender"):
      section==Section::collide?QStringLiteral("ParticleCollide"):section==Section::speed?QStringLiteral("ParticleSpeed"):
      section==Section::kill?QStringLiteral("ParticleKill"):section==Section::spin?QStringLiteral("ParticleSpin"):
      section==Section::align?QStringLiteral("ParticleAlign"):section==Section::follow?QStringLiteral("ParticleFollowPath"):section==Section::sprite?QStringLiteral("ParticleSprite"):
      section==Section::trail?QStringLiteral("ParticleTrail"):
      section==Section::repel?QStringLiteral("ParticleRepel"):section==Section::flock?QStringLiteral("ParticleFlock"):
      section==Section::condition?QStringLiteral("ParticleCondition"):section==Section::change_group?QStringLiteral("ParticleChangeGroup"):
      section==Section::grid_flow?QStringLiteral("ParticleGridFlow"):
      section==Section::avoid?QStringLiteral("ParticleAvoid"):
      section==Section::surface_follow?QStringLiteral("ParticleFollowSurface"):
      section==Section::form?QStringLiteral("ParticleForm"):
      section==Section::connect?QStringLiteral("ParticleConnect"):
      section==Section::kaleidoscope?QStringLiteral("ParticleKaleidoscope"):
      QStringLiteral("ParticleLook");
}
QString text(std::string_view id){return QString::fromUtf8(id.data(),qsizetype(id.size()));}
bool operator_section(Section section) {
  return section==Section::collide || section==Section::speed || section==Section::kill || section==Section::spin ||
      section==Section::align || section==Section::follow || section==Section::repel || section==Section::flock ||
      section==Section::condition || section==Section::change_group || section==Section::grid_flow ||
      section==Section::avoid || section==Section::surface_follow || section==Section::form;
}
}
ParticleSectionControls::ParticleSectionControls(core::EditorServices& editor,Section section,std::function<void()> changed,
    std::function<void()> preview,std::function<void(QString)> failed,QWidget* parent)
    :QWidget(parent),editor_(editor),section_(section),changed_(std::move(changed)),
     preview_(std::move(preview)),failed_(std::move(failed)),
     rows_(editor_,refresh_,edit_,{.number_row=section_name(section)+QStringLiteral("Field_"),
       .number_field=section_name(section)+QStringLiteral("_"),.check=section_name(section)+QStringLiteral("_"),
       .choice=section_name(section)+QStringLiteral("_"),.label={},.stream="Edit 3D Particles",.color="Edit 3D Particle Color",
       .edit="Edit 3D Particles",.reset="Reset 3D Particles"},particle_default,
       [this]{changed_();},[this]{preview_();},[this](QString message){failed_(std::move(message));},
       {.definition=[this](std::string_view id){return condition_definition(id);}}) {
  for(const auto& group:groups_of(section))for(const auto& row:group.rows) {
    ids_.push_back(row.first);if(!row.second.empty())ids_.push_back(row.second);
  }
  setObjectName(section_name(section)+QStringLiteral("Controls"));
  groups_=new QVBoxLayout(this);groups_->setContentsMargins(0,0,0,0);groups_->setSpacing(0);groups_->setAlignment(Qt::AlignTop);
  if(operator_section(section)) {
    // Hybrid Conditions (particles-3d.md 4.3): where this operator acts, and a shortcut that
    // wraps it in a new Condition. The strip persists across row rebuilds.
    auto* strip=new QWidget(this);strip->setObjectName(section_name(section)+QStringLiteral("Conditions"));
    auto* line=new QHBoxLayout(strip);line->setContentsMargins(4,2,4,4);line->setSpacing(6);
    applies_=new QLabel(strip);applies_->setObjectName(QStringLiteral("ParticleAppliesWhen"));
    applies_->setWordWrap(true);applies_->setTextFormat(Qt::RichText);
    applies_->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    bind_attribute_help(applies_,QStringLiteral("ParticleAppliesWhen"));
    connect(applies_,&QLabel::linkActivated,this,[this](const QString& id) {
      const core::Uuid condition{id.toStdString()};
      const auto result=editor_.session.set_selection({condition},condition);
      if(!result.ok)failed_(QString::fromStdString(result.message));
      QTimer::singleShot(0,this,[this]{changed_();});
    });
    add_condition_=new QToolButton(strip);add_condition_->setObjectName(QStringLiteral("ParticleAddCondition"));
    add_condition_->setText(QStringLiteral("+ Condition"));add_condition_->setAutoRaise(true);
    bind_attribute_help(add_condition_,QStringLiteral("ParticleAddCondition"));
    connect(add_condition_,&QToolButton::clicked,this,[this] {
      // Selection-aware creation wraps the selected operators and selects the Condition.
      const auto result=editor_.creation.create_particles_3d(core::Particle3DRole::condition,core::CreationMode::selection_aware);
      if(!result.ok)failed_(QString::fromStdString(result.message));
      QTimer::singleShot(0,this,[this]{changed_();});
    });
    line->addWidget(applies_,1);line->addWidget(add_condition_,0,Qt::AlignTop);
    groups_->addWidget(strip);
  }
  if(section==Section::appearance) {
    // The life editors persist across row rebuilds; they keep their own selection state.
    profiles_=new NodeProfileTabs(editor_,{
        {"particle-size-life","Size over Life","Multiplier of Size across normalized particle age, from birth (0) to death (1). Curve points and handles sample the current frame without resimulation."},
        {"particle-opacity-life","Opacity over Life","Multiplier of Opacity across normalized particle age. Zero hides a living particle; one preserves base coverage and emission. Curves sample the current frame without resimulation."}},
        "ParticleLifeProfiles",changed_,failed_,this,preview_);
    gradient_=new ParticleLifeGradientControls(editor_,changed_,preview_,failed_,profiles_);
    profiles_->addTab(gradient_,"Color over Life");
    auto* life=new CollapsibleAttributeSection(QStringLiteral("Over Life"),profiles_,this);
    life->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Maximum);groups_->addWidget(life);
  }
  if(section==Section::trail) {
    // Shaping from the particle (0) to the tail (1); persists across row rebuilds like the life editors.
    profiles_=new NodeProfileTabs(editor_,{
        {"particle-trail-width","Width along Trail","Multiplier of Width along the trail, from the particle (0) to the tail end (1). The default tapers to nothing at the tail. Curve points and handles sample the current frame without resimulation."},
        {"particle-trail-opacity","Opacity along Trail","Multiplier of Opacity along the trail, from the particle (0) to the tail end (1). Zero hides that part of the trail; the default fades it out towards the tail. Curves sample the current frame without resimulation."}},
        "ParticleTrailProfiles",changed_,failed_,this,preview_);
    gradient_=new ParticleLifeGradientControls(editor_,changed_,preview_,failed_,profiles_,true);
    profiles_->addTab(gradient_,"Color along Trail");
    auto* along=new CollapsibleAttributeSection(QStringLiteral("Along Trail"),profiles_,this);
    along->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Maximum);groups_->addWidget(along);
  }
  refresh();
}
void ParticleSectionControls::refresh() {
  if(edit_ && editor_.session.transaction_active())return;
  edit_.release();
  if(profiles_){profiles_->refresh();gradient_->refresh();}
  refresh_applies();
  // Value, Value 2 and Tolerance take the unit of the selected Conditions' Property.
  const int unit=section_==Section::condition?condition_unit():condition_unit_;
  condition_unit_=unit;
  // A unit change replaces the numeric controls. Include it in the shared layout
  // context so their old callbacks are retired before rebuilding the rows.
  std::vector<std::string> layout{std::to_string(unit)};
  // The Objects list of an Avoid or a Form and the Surfaces list of a Follow Surface have one row
  // per listed object.
  if(const auto* list=core::particle_3d_object_list(section_==Section::avoid?core::Particle3DRole::avoid:
      section_==Section::surface_follow?core::Particle3DRole::surface_follow:
      section_==Section::form?core::Particle3DRole::form:core::Particle3DRole::system))
    for(const auto& id:editor_.session.inspected_selection().ordered)
      if(const auto* owner=editor_.session.displayed_document().find_group(id);owner && owner->particles_3d)
        for(const auto& object:(*owner->particles_3d).*list->member)layout.push_back(object.text());
  if(refresh_.update(editor_,editor_.properties.common_properties({},ids_),layout,true)) {
    InspectorRefresh::refresh_animation(this);apply_modes();return;
  }
  rebuild();apply_modes();
}
void ParticleSectionControls::rebuild() {
  // Remove the previous groups (not the persistent life editors or the Conditions strip),
  // deferring deletion.
  for(int i=groups_->count()-1;i>=0;--i) {
    auto* widget=groups_->itemAt(i)->widget();
    if(!widget || (profiles_ && widget->isAncestorOf(profiles_)) || (applies_ && widget->isAncestorOf(applies_)))continue;
    delete groups_->takeAt(i);widget->hide();widget->deleteLater();
  }
  entries_.clear();
  const auto& descriptors=refresh_.properties();
  const auto find=[&](std::string_view id)->const core::PropertyDescriptor* {
    const auto found=std::ranges::find(descriptors,id,&core::PropertyDescriptor::id);
    return found==descriptors.end()?nullptr:&*found;
  };
  int at=applies_?1:0;
  for(const auto& group:groups_of(section_)) {
    if(std::ranges::none_of(group.rows,[&](const Row& row){return find(row.first) || (!row.second.empty() && find(row.second));}))continue;
    auto* body=new QWidget(this);auto* form=new QFormLayout(body);
    form->setContentsMargins(0,0,0,0);form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    QWidget* holder=body;
    if(!group.title.empty()) {
      auto* fold=new CollapsibleAttributeSection(text(group.title),body,this);
      // Groups keep their content height; spare panel height stays below them.
      fold->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Maximum);holder=fold;
    }
    // Shown now: a layout shows new children of a visible page only after a queued event.
    groups_->insertWidget(at++,holder);holder->show();
    for(const auto& row:group.rows) {
      if(const auto* list=core::particle_3d_object_list(row.first);list && row.first==list->prefix) {
        // A structural list: the shared object list, with drop from the Object Manager.
        const bool avoid=list->role==core::Particle3DRole::avoid,formed=list->role==core::Particle3DRole::form;
        ObjectListSpec objects;
        objects.prefix=list->prefix;
        objects.list_name=avoid?QStringLiteral("ParticleAvoidObjects"):formed?QStringLiteral("ParticleFormObjects"):
            QStringLiteral("ParticleFollowSurfaceObjects");
        objects.entry_name=avoid?QStringLiteral("ParticleAvoidObject"):formed?QStringLiteral("ParticleFormObject"):
            QStringLiteral("ParticleFollowSurfaceObject");
        objects.add_name=avoid?QStringLiteral("ParticleAvoidObjectAdd"):formed?QStringLiteral("ParticleFormObjectAdd"):
            QStringLiteral("ParticleFollowSurfaceObjectAdd");
        objects.select_name=avoid?QStringLiteral("ParticleAvoidSelectObjects"):formed?QStringLiteral("ParticleFormSelectObjects"):
            QStringLiteral("ParticleFollowSurfaceSelectObjects");
        objects.label=avoid || formed?"Objects":"Surfaces";
        objects.accessible=avoid?"Avoid objects":formed?"Form objects":"Follow Surface surfaces";
        objects.noun=avoid?"Avoid Object":formed?"Form Object":"Follow Surface Object";
        // The help ID is the list's property without the trailing dot.
        objects.help=text(list->prefix.substr(0,list->prefix.size()-1));
        objects.list=[list](const core::Document& document,const core::Uuid& target)->const std::vector<core::Uuid>* {
          const auto* owner=document.find_group(target);
          return owner && owner->particles_3d && owner->particles_3d->role==list->role?
              &((*owner->particles_3d).*list->member):nullptr;
        };
        add_object_list(*form,editor_,objects,changed_,failed_,&refresh_);
        continue;
      }
      const auto* first=find(row.first);const auto* second=row.second.empty()?nullptr:find(row.second);
      if(!first){first=second;second=nullptr;}
      if(!first)continue;
      if(first->id=="particles3d.rate") {
        auto* row_widget=new QWidget(body);
        auto* line=new QHBoxLayout(row_widget);line->setContentsMargins(0,0,0,0);line->setSpacing(4);
        auto* field=rows_.number(*first,row_widget);line->addWidget(field,1);
        auto* buttons=new QWidget(row_widget);buttons->setObjectName(QStringLiteral("ParticleBirthRateButtons"));
        auto* pair=new QHBoxLayout(buttons);pair->setContentsMargins(0,0,0,0);pair->setSpacing(0);
        const auto apply=[this,field](double value,core::PropertyEditMode mode) {
          ui::run_field_menu_command(field->editor(),field,[this,value,mode] {
            const auto result=editor_.properties.set_properties({{"particles3d.rate",value,mode}},"Change Birth Rate");
            if(!result.ok)failed_(QString::fromStdString(result.message));
            QTimer::singleShot(0,this,[this]{changed_();});
          });
        };
        for(const bool twice:{true,false}) {
          auto* button=new QToolButton(buttons);
          const auto id=twice?QStringLiteral("ParticleBirthRateDouble"):QStringLiteral("ParticleBirthRateHalf");
          button->setObjectName(id);button->setFixedSize(34,34);
          button->setText(twice?QStringLiteral("×2"):QStringLiteral("½"));
          button->setAccessibleName(twice?QStringLiteral("Double birth rate"):QStringLiteral("Halve birth rate"));
          bind_attribute_help(button,id);pair->addWidget(button);
          connect(button,&QToolButton::clicked,field,[apply,twice]{apply(twice?2.0:0.5,core::PropertyEditMode::multiply);});
        }
        line->addWidget(buttons);
        auto* presets=new MenuButton(row_widget);presets->setObjectName(QStringLiteral("ParticleBirthRatePresets"));
        presets->setText(QStringLiteral("Presets"));presets->setAccessibleName(QStringLiteral("Birth rate presets"));
        bind_attribute_help(presets,QStringLiteral("ParticleBirthRatePresets"));
        auto* menu=new QMenu(presets);
        for(const int value:{1,5,10,100,1000,10000,100000})
          connect(menu->addAction(QString::number(value)),&QAction::triggered,field,
              [apply,value]{apply(value,core::PropertyEditMode::absolute);});
        presets->setMenu(menu);line->addWidget(presets);
        form->addRow(row_widget);entries_.push_back({row.first,row_widget,row_widget,form});continue;
      }
      if(second && first->type==core::PropertyType::number && second->type==core::PropertyType::number) {
        auto* pair=new QWidget(body);pair->setObjectName(section_name(section_)+QStringLiteral("Pair_")+text(row.first));
        auto* line=new QHBoxLayout(pair);line->setContentsMargins(0,0,0,0);line->setSpacing(4);
        auto* a=rows_.number(*first,pair);auto* b=rows_.number(*second,pair);line->addWidget(a);line->addWidget(b);
        form->addRow(pair);entries_.push_back({row.first,a,pair,form});entries_.push_back({row.second,b,pair,form});continue;
      }
      if(first->id==core::kParticle3DChangeTarget || first->id==core::kParticle3DEventSource || first->id==core::kParticle3DSpawnCondition ||
          first->id==core::kParticle3DEmitterSource) {
        // A structural reference: the shared picker, with drop from the Object Manager.
        auto* field=rows_.reference(*first,body);QWidget* line_widget=field;
        if(first->id==core::kParticle3DSpawnCondition) {
          // + creates a Condition testing the chosen property, picks it and selects it.
          line_widget=new QWidget(body);line_widget->setObjectName(QStringLiteral("ParticleSpawnConditionRow"));
          auto* line=new QHBoxLayout(line_widget);line->setContentsMargins(0,0,0,0);line->setSpacing(4);
          auto* add=new QToolButton(line_widget);add->setObjectName(QStringLiteral("ParticleAddSpawnCondition"));
          add->setText(QStringLiteral("+"));add->setAutoRaise(true);add->setPopupMode(QToolButton::InstantPopup);
          add->setAccessibleName(QStringLiteral("New spawn Condition"));
          bind_attribute_help(add,QStringLiteral("ParticleAddSpawnCondition"));
          auto* menu=new QMenu(add);menu->setObjectName(QStringLiteral("ParticleSpawnConditionMenu"));
          if(const auto* tests=core::find_property_definition(core::kParticle3DConditionProperty))
            for(const auto& option:tests->options) {
              // events.comp has no Field results yet and no Avoid state.
              if(core::Particle3DConditionProperty(option.index)==core::Particle3DConditionProperty::field ||
                  core::Particle3DConditionProperty(option.index)==core::Particle3DConditionProperty::avoided)continue;
              connect(menu->addAction(QString::fromStdString(option.label)),&QAction::triggered,this,[this,index=option.index] {
                const auto result=editor_.creation.create_spawn_condition(core::Particle3DConditionProperty(index));
                if(!result.ok)failed_(QString::fromStdString(result.message));
                QTimer::singleShot(0,this,[this]{changed_();});
              });
            }
          add->setMenu(menu);line->addWidget(field,1);line->addWidget(add,0);
        }
        form->addRow(rows_.label(text(first->label),field,*first),line_widget);entries_.push_back({row.first,line_widget,line_widget,form});
        continue;
      }
      for(const auto* descriptor:{first,second})if(descriptor) {
        rows_.add_row(*form,*descriptor);
        // The row just added: a field, or a spanning row for numbers and checkboxes.
        const int last=form->rowCount()-1;auto* item=form->itemAt(last,QFormLayout::FieldRole);
        if(!item)item=form->itemAt(last,QFormLayout::SpanningRole);
        if(auto* widget=item?item->widget():nullptr)entries_.push_back({descriptor==first?row.first:row.second,widget,widget,form});
      }
    }
    // Disk cache (7.7): the bake, clear and export commands under the Cache settings.
    if(section_==Section::render && group.title=="Cache") {
      auto* strip=new ParticleCacheStrip(editor_,[this]{changed_();},[this](QString message){failed_(std::move(message));},body);
      form->addRow(strip);
    }
  }
}
void ParticleSectionControls::show_row(std::string_view id,bool visible) {
  const auto entry=std::ranges::find(entries_,id,&Entry::id);
  if(entry==entries_.end())return;
  if(entry->row==entry->widget){entry->form->setRowVisible(entry->row,visible);return;}
  // A paired value hides alone; the row disappears with its last visible value.
  entry->widget->setVisible(visible);
  const bool any=std::ranges::any_of(entries_,[&](const Entry& other){return other.row==entry->row && !other.widget->isHidden();});
  entry->form->setRowVisible(entry->row,any);
}
// Rows follow the displayed values of the selected objects: the Emitter dimensions any
// selected Shape uses with Fill/Stroke or Volume/Surface names, the timing rows any
// selected Emission mode uses, Sprite Pick rows and Custom shutter rows.
// While every selected appearance owner resolves a Material (shader-graph.md 4.3, 10.2), the
// look settings it replaces (5.8, D8) are disabled and say which Material; they keep their
// values for when the tag is removed.
void ParticleSectionControls::apply_material_override(const core::Document& document) {
  QString material;
  bool owners{},all{true};
  for(const auto& id:editor_.session.inspected_selection().ordered) {
    const auto* group=document.find_group(id);
    if(!group || !group->particles_3d || !core::particle_3d_has_appearance(group->particles_3d->role))continue;
    owners=true;
    const auto resolved=document.surface_materials.resolve_object(id);
    const auto* item=resolved.material.empty()?nullptr:document.surface_materials.find(resolved.material);
    if(!item){all=false;continue;}
    const auto name=QStringLiteral("'%1'").arg(QString::fromStdString(item->name));
    material=material.isEmpty() || material==name?name:QStringLiteral("several Materials");
  }
  const bool replaced=owners && all;
  const auto mark=[&](QWidget* widget) {
    if(!widget)return;
    widget->setEnabled(!replaced);
    widget->setProperty(attribute_help_override_key,replaced?QStringLiteral("ParticleLookMaterialOverride"):QString{});
    widget->setProperty(attribute_help_override_argument_key,replaced?material:QString{});
  };
  for(const auto id:{std::string_view{"particles3d.look_color"},std::string_view{"particles3d.hue_variation"},
      std::string_view{"particles3d.look_opacity"},std::string_view{"particles3d.opacity_variation"}}) {
    const auto entry=std::ranges::find(entries_,id,&Entry::id);
    if(entry!=entries_.end())mark(entry->widget);
  }
  // Opacity over Life and Color over Life; Size over Life still applies.
  if(profiles_)for(int page=1;page<profiles_->count();++page)mark(profiles_->widget(page));
}
void ParticleSectionControls::apply_modes() {
  const auto& document=editor_.session.displayed_document();
  const auto each=[&](auto&& visit) {
    for(const auto& id:editor_.session.inspected_selection().ordered)
      if(const auto* group=document.find_group(id);group && group->particles_3d)visit(*group->particles_3d);
  };
  if(section_==Section::appearance) {
    // Streak rows while any selected appearance owner draws Streaks.
    bool streak{};each([&](const core::Particle3DIntent& value){streak|=core::particle_3d_has_appearance(value.role) &&
        value.look_shape==core::Particle3DShape::streak;});
    show_row("particles3d.streak_length",streak);show_row("particles3d.streak_max_length",streak);
    // Pick while any selected appearance owner draws Sprites or Objects; Seed while one picks
    // at Random.
    bool picks{},random{};each([&](const core::Particle3DIntent& value) {
      if(!core::particle_3d_has_appearance(value.role) || !core::particle_3d_picks(value.look_shape))return;
      picks=true;random|=value.sprite_pick==core::Particle3DSpritePick::random;
    });
    show_row("particles3d.sprite_pick",picks);show_row("particles3d.sprite_seed",random);
    apply_material_override(document);
    return;
  }
  if(section_==Section::render) {
    bool custom{};each([&](const core::Particle3DIntent& value){custom|=value.role==core::Particle3DRole::system &&
        value.shutter==core::Particle3DShutter::custom;});
    show_row("particles3d.shutter_angle",custom);show_row("particles3d.shutter_phase",custom);
    // Retime values for the Modes any selected System uses.
    bool speed{},frame{},retimed{};each([&](const core::Particle3DIntent& value) {
      if(value.role!=core::Particle3DRole::system)return;
      speed|=value.cache_retime==core::Particle3DCacheRetime::speed;frame|=value.cache_retime==core::Particle3DCacheRetime::frame;
    });
    retimed=speed || frame;
    show_row("particles3d.cache_speed",speed);show_row("particles3d.cache_offset",speed);
    show_row("particles3d.cache_frame",frame);show_row(core::kParticle3DCacheOutside,retimed);
    return;
  }
  if(section_==Section::collide) {
    // Dimensions any selected Shape uses; Side for solids; Bounce and Friction for Bounce.
    bool solid{},round{},boxed{},capsule{},bounce{};
    each([&](const core::Particle3DIntent& value) {
      if(value.role!=core::Particle3DRole::collide)return;
      const auto shape=value.collide_shape;
      solid|=shape!=core::Particle3DColliderShape::plane;boxed|=shape==core::Particle3DColliderShape::box;
      capsule|=shape==core::Particle3DColliderShape::capsule;round|=capsule || shape==core::Particle3DColliderShape::sphere;
      bounce|=value.collision==core::Particle3DCollision::bounce;
    });
    show_row(core::kParticle3DCollideSide,solid);show_row("particles3d.collide_radius",round);
    show_row("particles3d.collide_width",boxed);show_row("particles3d.collide_height",boxed || capsule);show_row("particles3d.collide_depth",boxed);
    show_row("particles3d.bounce",bounce);show_row("particles3d.friction",bounce);
    return;
  }
  if(section_==Section::connect) {
    // Color applies to Custom Color lines, Fade Start to Distance Fade.
    bool custom{},fade{};
    each([&](const core::Particle3DIntent& value) {
      if(value.role!=core::Particle3DRole::connect)return;
      custom|=value.connect_color_mode==core::Particle3DConnectColor::custom;
      fade|=value.connect_fade;
    });
    show_row(core::kParticle3DConnectLineColor,custom);
    show_row("particles3d.connect_fade_start",fade);
    return;
  }
  if(section_==Section::kaleidoscope) {
    // Axis, Sectors and Alternate Reflection describe the radial copies, which Radial Off removes.
    bool radial{};
    each([&](const core::Particle3DIntent& value) {
      radial|=value.role==core::Particle3DRole::kaleidoscope && value.kaleidoscope_radial!=core::Particle3DKaleidoscopeRadial::off;
    });
    show_row(core::kParticle3DKaleidoscopeAxis,radial);
    show_row("particles3d.kaleidoscope_sectors",radial);
    show_row(core::kParticle3DKaleidoscopeAlternate,radial);
    return;
  }
  if(section_==Section::avoid) {
    // Only Change Direction searches for a free direction; Thickness and Own Trail describe
    // the Trails, which Avoid Trails switches off.
    bool turns{},trails{};
    each([&](const core::Particle3DIntent& value) {
      turns|=value.role==core::Particle3DRole::avoid && value.avoid_response==core::Particle3DAvoidResponse::change_direction;
      trails|=value.role==core::Particle3DRole::avoid && value.avoid_trails;
    });
    show_row("particles3d.avoid_turn_angle",turns);
    show_row("particles3d.avoid_tries",turns);
    show_row(core::kParticle3DAvoidBlocked,turns);
    show_row("particles3d.avoid_thickness",trails);
    show_row(core::kParticle3DAvoidOwn,trails);
    return;
  }
  if(section_==Section::surface_follow) {
    // Adhesion and its variation describe the hold, which only Separate limits.
    bool separate{};
    each([&](const core::Particle3DIntent& value) {
      separate|=value.role==core::Particle3DRole::surface_follow && value.surface_separate;
    });
    show_row("particles3d.surface_adhesion",separate);
    show_row("particles3d.surface_adhesion_variation",separate);
    return;
  }
  if(section_==Section::grid_flow) {
    // The values every selected Grid Flow uses: the lattice travels by Distance along the axes
    // at right angles, and Pitch needs the third dimension.
    bool snap{},free{},distance{},time{},pitch{},spatial{};
    each([&](const core::Particle3DIntent& value) {
      if(value.role!=core::Particle3DRole::grid_flow)return;
      snap|=value.grid_snap;free|=!value.grid_snap;
      const bool by_time=value.grid_change==core::Particle3DGridChange::time && !value.grid_snap;
      time|=by_time;distance|=!by_time;
      spatial|=value.grid_plane==core::Particle3DGridPlane::any;
      pitch|=value.grid_plane==core::Particle3DGridPlane::any && !value.grid_snap;
    });
    show_row(core::kParticle3DGridChange,free);
    show_row("particles3d.grid_distance",distance);show_row("particles3d.grid_time",time);
    show_row("particles3d.grid_heading",free);show_row("particles3d.grid_heading_variation",free);
    show_row("particles3d.grid_pitch",pitch);show_row("particles3d.grid_pitch_variation",pitch);
    show_row("particles3d.grid_pitch_chance",spatial);
    show_row("particles3d.grid_constrain",free);
    show_row("particles3d.grid_cell",snap);
    return;
  }
  if(section_==Section::form) {
    // The values every selected Approach uses: Time, or Particle Speed with its braking.
    bool time{},speed{},braking{};
    each([&](const core::Particle3DIntent& value) {
      if(value.role!=core::Particle3DRole::form)return;
      const bool by_speed=value.form_approach==core::Particle3DFormApproach::speed;
      time|=!by_speed;speed|=by_speed;braking|=by_speed && value.form_braking;
    });
    show_row("particles3d.form_time",time);show_row("particles3d.form_time_variation",time);
    show_row("particles3d.form_min_speed",speed);show_row(core::kParticle3DFormBraking,speed);
    show_row("particles3d.form_brake_distance",braking);
    // Align Distance and Strength while any selected Form aligns.
    bool align{};
    each([&](const core::Particle3DIntent& value){align|=value.role==core::Particle3DRole::form && value.form_align;});
    show_row("particles3d.form_align_distance",align);show_row("particles3d.form_align_strength",align);
    return;
  }
  if(section_==Section::speed) {
    // The values every selected Mode uses.
    bool limit{},set{},scale{};
    each([&](const core::Particle3DIntent& value) {
      if(value.role!=core::Particle3DRole::speed)return;
      limit|=value.speed_mode==core::Particle3DSpeedMode::limit;set|=value.speed_mode==core::Particle3DSpeedMode::set;
      scale|=value.speed_mode==core::Particle3DSpeedMode::scale;
    });
    show_row("particles3d.speed_minimum",limit);show_row("particles3d.speed_maximum",limit);
    show_row("particles3d.speed_target",set);show_row("particles3d.speed_scale",scale);
    return;
  }
  if(section_==Section::kill) {
    // The values every selected Mode uses, and the dimensions any selected Region uses.
    bool rate{},age{},collisions{},speed{},region{},round{},boxed{},capsule{};
    each([&](const core::Particle3DIntent& value) {
      if(value.role!=core::Particle3DRole::kill)return;
      age|=value.kill_mode==core::Particle3DKillMode::age;speed|=value.kill_mode==core::Particle3DKillMode::speed;
      collisions|=value.kill_mode==core::Particle3DKillMode::collisions;rate|=value.kill_mode==core::Particle3DKillMode::field;
      if(value.kill_mode!=core::Particle3DKillMode::region)return;
      region=true;const auto shape=value.kill_shape;
      boxed|=shape==core::Particle3DColliderShape::box;capsule|=shape==core::Particle3DColliderShape::capsule;
      round|=capsule || shape==core::Particle3DColliderShape::sphere;
    });
    show_row("particles3d.kill_rate",rate);show_row("particles3d.kill_age",age);show_row("particles3d.kill_collisions",collisions);show_row("particles3d.kill_minimum",speed);show_row("particles3d.kill_maximum",speed);
    show_row(core::kParticle3DKillShape,region);show_row(core::kParticle3DKillSide,region);show_row("particles3d.kill_radius",round);
    show_row("particles3d.kill_width",boxed);show_row("particles3d.kill_height",boxed || capsule);show_row("particles3d.kill_depth",boxed);
    return;
  }
  if(section_==Section::condition) {
    // Extract for vectors, the values any selected Comparison reads; Chance Only, Collided, Died and Avoided compare nothing.
    bool vector{},compare{},range{},tolerance{};
    each([&](const core::Particle3DIntent& value) {
      if(value.role!=core::Particle3DRole::condition || value.condition_property==core::Particle3DConditionProperty::always ||
          value.condition_property==core::Particle3DConditionProperty::collided ||
          value.condition_property==core::Particle3DConditionProperty::died ||
          value.condition_property==core::Particle3DConditionProperty::avoided)return;
      compare=true;
      vector|=value.condition_property==core::Particle3DConditionProperty::position ||
          value.condition_property==core::Particle3DConditionProperty::velocity;
      range|=value.condition_comparison==core::Particle3DComparison::between || value.condition_comparison==core::Particle3DComparison::outside;
      tolerance|=value.condition_comparison==core::Particle3DComparison::equal ||
          value.condition_comparison==core::Particle3DComparison::not_equal;
    });
    show_row(core::kParticle3DConditionExtract,vector);show_row(core::kParticle3DConditionComparison,compare);
    show_row("particles3d.condition_value",compare);show_row("particles3d.condition_value_2",range);
    show_row("particles3d.condition_tolerance",tolerance);
    return;
  }
  if(section_!=Section::emitter)return;
  bool flat{},solid{},line{},round{},boxed{},rectangle{},rate{},window{},burst{},timed_burst{},events{},image{},object{},volume{},grid{};
  // Even and Branches apply along lines, outlines and particle paths (Branches also Object Edges).
  bool lined{},even{},fanned{},branched{},counted{};
  each([&](const core::Particle3DIntent& value) {
    if(!core::particle_3d_emitter(value.role))return;
    // Shape Particles spawns from its Source particles by Emission; a Burst has no window there.
    const bool particles=value.emitter_shape==core::Particle3DEmitterShape::particles;
    events|=particles;image|=value.emitter_shape==core::Particle3DEmitterShape::image;
    object|=value.emitter_shape==core::Particle3DEmitterShape::object;
    if(value.emitter_shape==core::Particle3DEmitterShape::object && value.object_emit==core::Particle3DObjectEmit::volume) {
      volume=true;grid|=value.object_fill==core::Particle3DObjectFill::grid;
    }
    const bool along=core::particle_3d_lined(value.emitter_shape,value.emit_from==core::Particle3DEmitFrom::stroke);
    const bool spaced=along && value.distribution==core::Particle3DDistribution::even;
    const bool edges=value.emitter_shape==core::Particle3DEmitterShape::object && value.object_emit==core::Particle3DObjectEmit::edges;
    lined|=along;even|=spaced;fanned|=along || edges;branched|=(along || edges) && value.branches>1;
    // Even Shape Particles spawns by travel; an Even Burst on a line births once on every point.
    rate|=value.emission!=core::Particle3DEmission::burst && !(particles && spaced);
    window|=value.emission==core::Particle3DEmission::interval;
    burst|=value.emission==core::Particle3DEmission::burst && !(particles && spaced);
    counted|=value.emission==core::Particle3DEmission::burst && !spaced;
    timed_burst|=!particles && value.emission==core::Particle3DEmission::burst;
    if(particles)return;
    const auto shape=value.emitter_shape;
    flat|=core::particle_3d_flat(shape);solid|=core::particle_3d_solid(shape);
    line|=shape==core::Particle3DEmitterShape::line;rectangle|=shape==core::Particle3DEmitterShape::rectangle;
    round|=shape==core::Particle3DEmitterShape::disc || shape==core::Particle3DEmitterShape::sphere;
    boxed|=shape==core::Particle3DEmitterShape::box;
  });
  show_row(core::kParticle3DEmitFrom,flat || solid);show_row("particles3d.radius",round);
  show_row("particles3d.width",line || rectangle || boxed);show_row("particles3d.height",rectangle || boxed);show_row("particles3d.depth",boxed);
  show_row(core::kParticle3DEventSource,events);show_row(core::kParticle3DSpawnCondition,events);show_row(core::kParticle3DInheritColor,events || image || object);
  show_row(core::kParticle3DEmitterSource,image || object);show_row(core::kParticle3DImageWeight,image);
  show_row(core::kParticle3DObjectEmit,object);show_row(core::kParticle3DObjectFill,volume);show_row("particles3d.object_spacing",grid);
  show_row("particles3d.rate",rate);show_row("particles3d.burst_count",counted);show_row("particles3d.burst_interval",burst);
  show_row(core::kParticle3DDistribution,lined);show_row("particles3d.spacing",even);show_row("particles3d.spacing_jitter",even);
  show_row("particles3d.branches",fanned);show_row("particles3d.branch_angle",branched);show_row("particles3d.branch_angle_variation",branched);
  show_row("particles3d.branch_roll",branched);show_row("particles3d.branch_roll_variation",branched);
  show_row("particles3d.emission_start",window || timed_burst);show_row("particles3d.emission_end",window || timed_burst);
  const auto from_entry=std::ranges::find(entries_,core::kParticle3DEmitFrom,&Entry::id);
  if(auto* from=from_entry==entries_.end()?nullptr:qobject_cast<QComboBox*>(from_entry->widget); from && from->count()==2) {
    from->setItemText(0,flat && solid?QStringLiteral("Fill / Volume"):solid?QStringLiteral("Volume"):QStringLiteral("Fill"));
    from->setItemText(1,flat && solid?QStringLiteral("Stroke / Surface"):solid?QStringLiteral("Surface"):QStringLiteral("Stroke"));
  }
}
int ParticleSectionControls::condition_unit() const {
  int unit=-2;
  for(const auto& id:editor_.session.inspected_selection().ordered)
    if(const auto* group=editor_.session.displayed_document().find_group(id);group && group->particles_3d &&
        group->particles_3d->role==core::Particle3DRole::condition) {
      const int property=int(group->particles_3d->condition_property);
      if(unit!=-2 && unit!=property)return -1;
      unit=property;
    }
  return unit;
}
const core::PropertyDefinition* ParticleSectionControls::condition_definition(std::string_view id) const {
  if(id!="particles3d.condition_value" && id!="particles3d.condition_value_2" && id!="particles3d.condition_tolerance")return nullptr;
  // One presentation per Property: seconds, a share of the lifespan, px/s or px.
  static const auto variants=[] {
    std::array<std::array<core::PropertyDefinition,3>,core::kParticle3DConditionProperties.size()> result;
    constexpr std::array<std::string_view,3> ids{"particles3d.condition_value","particles3d.condition_value_2","particles3d.condition_tolerance"};
    for(std::size_t property=0;property<result.size();++property)
      for(std::size_t i=0;i<ids.size();++i) {
        auto& definition=result[property][i];definition=*core::find_property_definition(ids[i]);
        using P=core::Particle3DConditionProperty;
        switch(P(property)) {
          case P::age: definition.unit=" s";break;
          case P::life:
            // Life never passes 100%: a particle takes its last test at its death, at 100%.
            definition.unit="%";definition.display_scale=100;definition.decimals=1;
            if(i<2){definition.minimum=0;definition.maximum=1;}
            break;
          case P::speed: case P::velocity: definition.unit=" px/s";break;
          case P::position: definition.unit=" px";break;
          case P::field:
            // Stacks may leave 0-100% through Value layers and Math, so the value stays open.
            definition.unit="%";definition.display_scale=100;definition.decimals=1;
            break;
          case P::always: case P::collisions: case P::collided: case P::died: case P::avoided: break;
        }
      }
    return result;
  }();
  if(condition_unit_<0 || condition_unit_>=int(variants.size()))return nullptr;
  const auto index=id=="particles3d.condition_value"?0:id=="particles3d.condition_value_2"?1:2;
  return &variants[std::size_t(condition_unit_)][std::size_t(index)];
}
void ParticleSectionControls::refresh_applies() {
  if(!applies_)return;
  // The enclosing Conditions of the selected operators, each a link selecting it; a Condition
  // page lists its outer Conditions. Differing chains read as mixed.
  const auto& document=editor_.session.document();
  const auto& selected=editor_.session.inspected_selection().ordered;
  std::optional<std::vector<core::Uuid>> chain;bool mixed{};
  for(const auto& id:selected) {
    auto own=core::particle_3d_condition_chain(document,id);
    if(!chain)chain=std::move(own);
    else if(*chain!=own)mixed=true;
  }
  add_condition_->setEnabled(!selected.empty());
  if(mixed){applies_->setText(QStringLiteral("Applies when: <i>mixed</i>"));return;}
  if(!chain || chain->empty()) {
    applies_->setText(QStringLiteral("Applies to every particle in its scope"));return;
  }
  constexpr std::array words{" and ", " or ", " xor ", " and not "};
  QString result,bypassed;
  for(const auto& id:*chain) {
    const auto& value=*document.find_group(id)->particles_3d;
    const auto link=QStringLiteral("<a href=\"%1\">%2</a>").arg(QString::fromStdString(id.text()),
        QString::fromStdString(core::particle_3d_condition_test_text(value)).toHtmlEscaped());
    if(value.condition_bypass)bypassed+=(bypassed.isEmpty()?QString{}:QStringLiteral(", "))+link;
    else if(result.isEmpty())result=(value.condition_combine==core::Particle3DCombine::not_?QStringLiteral("not "):QString{})+link;
    else result+=QString::fromLatin1(words[std::size_t(value.condition_combine)])+link;
  }
  if(result.isEmpty())result=QStringLiteral("every particle in its scope");
  if(!bypassed.isEmpty())result+=QStringLiteral(" (bypassed: %1)").arg(bypassed);
  applies_->setText(QStringLiteral("Applies when: ")+result);
}
} // namespace vecto::ui::windows
