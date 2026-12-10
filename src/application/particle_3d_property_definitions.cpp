#include "particle_3d_property_definitions.hpp"
#include "vecto/core/particles_3d.hpp"

namespace vecto::core {
void append_particle_3d_property_definitions(std::vector<PropertyDefinition>& result) {
  result.push_back({.id=kParticle3DSpace, .label="Simulation Space", .type=PropertyType::number,
      .minimum=0, .maximum=1, .step=1, .decimals=0, .section="3D Particles", .tooltip=kParticle3DSpaceHelp});
  result.push_back({.id=kParticle3DEmitterShape, .label="Shape", .type=PropertyType::string, .options={{0,"point","Point"},{1,"line","Line"},
      {2,"rectangle","Rectangle"},{3,"disc","Disc"},{4,"sphere","Sphere"},{5,"box","Box"},{6,"shape","Shape"},{7,"particles","Particles"},{8,"image","Image"},{9,"object","Object"}},
      .section="Emitter", .tooltip=kParticle3DEmitterShapeHelp});
  result.push_back({.id=kParticle3DEventSource, .label="Source", .type=PropertyType::string, .section="Emitter", .tooltip=kParticle3DEventSourceHelp});
  result.push_back({.id=kParticle3DEmitterSource, .label="Source", .type=PropertyType::string, .section="Emitter", .tooltip=kParticle3DEmitterSourceHelp});
  result.push_back({.id=kParticle3DImageWeight, .label="Image Weight", .type=PropertyType::string, .options={{0,"alpha","Alpha"},
      {1,"luminance","Luminance"},{2,"darkness","Darkness"}}, .section="Emitter", .tooltip=kParticle3DImageWeightHelp});
  result.push_back({.id=kParticle3DObjectEmit, .label="Emit From", .type=PropertyType::string, .options={{0,"surface","Surface"},
      {1,"edges","Edges"},{2,"vertices","Vertices"},{3,"volume","Volume"},{4,"splats","Splats"}}, .section="Emitter", .tooltip=kParticle3DObjectEmitHelp});
  result.push_back({.id=kParticle3DObjectFill, .label="Volume Fill", .type=PropertyType::string, .options={{0,"random_exact","Random Exact"},
      {1,"random_fast","Random Fast"},{2,"grid","Grid"}}, .section="Emitter", .tooltip=kParticle3DObjectFillHelp});
  result.push_back({.id=kParticle3DSpawnCondition, .label="Condition", .type=PropertyType::string, .section="Emitter", .tooltip=kParticle3DSpawnConditionHelp});
  result.push_back({.id=kParticle3DInheritColor, .label="Inherit Color", .type=PropertyType::boolean, .section="Emitter", .tooltip=kParticle3DInheritColorHelp});
  result.push_back({.id=kParticle3DEmitFrom, .label="Emit From", .type=PropertyType::string, .options={{0,"fill","Fill"},{1,"stroke","Stroke"}},
      .section="Emitter", .tooltip=kParticle3DEmitFromHelp});
  result.push_back({.id=kParticle3DDistribution, .label="Distribution", .type=PropertyType::string, .options={{0,"random","Random"},
      {1,"even","Even"}}, .section="Emitter", .tooltip=kParticle3DDistributionHelp});
  result.push_back({.id=kParticle3DDirection, .label="Direction", .type=PropertyType::string, .options={{0,"outward","Outward"},{1,"inward","Inward"},
      {2,"both","Inward and Outward"},{3,"axis","Emitter Axis"},{4,"random","Random"}}, .section="Emission", .tooltip=kParticle3DDirectionHelp});
  result.push_back({.id=kParticle3DEmission, .label="Emission", .type=PropertyType::string, .options={{0,"always","Always"},{1,"interval","Start to End"},
      {2,"burst","Burst"}}, .section="Emission", .tooltip=kParticle3DEmissionHelp});
  result.push_back({.id=kParticle3DShutter, .label="Shutter", .type=PropertyType::string, .options={{0,"artboard","Artboard"},{1,"custom","Custom"}},
      .section="Render", .tooltip=kParticle3DShutterHelp});
  result.push_back({.id=kParticle3DColliderShape, .label="Shape", .type=PropertyType::string, .options={{0,"plane","Plane"},{1,"box","Box"},
      {2,"sphere","Sphere"},{3,"capsule","Capsule"}}, .section="Collide", .tooltip=kParticle3DColliderShapeHelp});
  result.push_back({.id=kParticle3DCollideSide, .label="Side", .type=PropertyType::string, .options={{0,"outside","Outside"},{1,"inside","Inside"}},
      .section="Collide", .tooltip=kParticle3DCollideSideHelp});
  result.push_back({.id=kParticle3DCollision, .label="Response", .type=PropertyType::string, .options={{0,"bounce","Bounce"},{1,"stick","Stick"},
      {2,"kill","Kill"}}, .section="Collide", .tooltip=kParticle3DCollisionHelp});
  result.push_back({.id=kParticle3DSpeedMode, .label="Mode", .type=PropertyType::string, .options={{0,"limit","Limit"},{1,"set","Set"},
      {2,"scale","Scale"}}, .section="Speed", .tooltip=kParticle3DSpeedModeHelp});
  result.push_back({.id=kParticle3DKillMode, .label="Mode", .type=PropertyType::string, .options={{0,"age","Age"},{1,"speed","Speed"},
      {2,"region","Region"},{3,"collisions","Collisions"},{4,"field","Field"}}, .section="Kill", .tooltip=kParticle3DKillModeHelp});
  result.push_back({.id=kParticle3DKillShape, .label="Region", .type=PropertyType::string, .options={{0,"plane","Plane"},{1,"box","Box"},
      {2,"sphere","Sphere"},{3,"capsule","Capsule"}}, .section="Kill", .tooltip=kParticle3DKillShapeHelp});
  result.push_back({.id=kParticle3DKillSide, .label="Side", .type=PropertyType::string, .options={{0,"outside","Outside"},{1,"inside","Inside"}},
      .section="Kill", .tooltip=kParticle3DKillSideHelp});
  result.push_back({.id=kParticle3DSpinAxis, .label="Axis", .type=PropertyType::string, .options={{0,"random","Random"},{1,"x","X"},{2,"y","Y"},
      {3,"z","Z"}}, .section="Spin", .tooltip=kParticle3DSpinAxisHelp});
  result.push_back({.id=kParticle3DAlignAxis, .label="Axis", .type=PropertyType::string, .options={{0,"x","X"},{1,"y","Y"},{2,"z","Z"}},
      .section="Align", .tooltip=kParticle3DAlignAxisHelp});
  result.push_back({.id=kParticle3DFollowEnd, .label="End", .type=PropertyType::string, .options={{0,"release","Release"},{1,"loop","Loop"},
      {2,"kill","Kill"}}, .section="Follow Path", .tooltip=kParticle3DFollowEndHelp});
  result.push_back({.id=kParticle3DSpriteTiming, .label="Timing", .type=PropertyType::string, .options={{0,"play_once","Play Once"},
      {1,"loop","Loop"},{2,"random_loop","Random Loop"},{3,"random_frame","Random Frame"},{4,"frame_by_age","Frame by Age"}},
      .section="Sprite", .tooltip=kParticle3DSpriteTimingHelp});
  result.push_back({.id=kParticle3DTrailBlend, .label="Blend", .type=PropertyType::string, .options={{0,"normal","Normal"},{1,"add","Add"}},
      .section="Trail", .tooltip=kParticle3DTrailBlendHelp});
  result.push_back({.id=kParticle3DTrailColor, .label="Color", .type=PropertyType::string, .options={{0,"particle","Particle × Gradient"},
      {1,"gradient","Gradient"}}, .section="Trail", .tooltip=kParticle3DTrailColorHelp});
  result.push_back({.id=kParticle3DNeighbourMode, .label="Mode", .type=PropertyType::string, .options={{0,"exact","Exact"},{1,"fast","Fast"}},
      .section="Neighbours", .tooltip=kParticle3DNeighbourModeHelp});
  result.push_back({.id=kParticle3DNeighbours, .label="Neighbours", .type=PropertyType::string, .options={{0,"scope","Scope"},
      {1,"all","All Particles"}}, .section="Neighbours", .tooltip=kParticle3DNeighboursHelp});
  result.push_back({.id=kParticle3DConditionProperty, .label="Property", .type=PropertyType::string, .options={{0,"always","Chance Only"},
      {1,"age","Age"},{2,"life","Life"},{3,"speed","Speed"},{4,"position","Position"},{5,"velocity","Velocity"},
      {6,"collisions","Collisions"},{7,"collided","Collided"},{8,"died","Died"},{9,"field","Field"},
      {10,"avoided","Avoided"}},
      .section="Condition", .tooltip=kParticle3DConditionPropertyHelp});
  result.push_back({.id=kParticle3DConditionExtract, .label="Extract", .type=PropertyType::string, .options={{0,"x","X"},{1,"y","Y"},
      {2,"z","Z"},{3,"length","Length"}}, .section="Condition", .tooltip=kParticle3DConditionExtractHelp});
  result.push_back({.id=kParticle3DConditionComparison, .label="Comparison", .type=PropertyType::string, .options={{0,"greater","Greater Than"},
      {1,"less","Less Than"},{2,"equal","Equal"},{3,"not_equal","Not Equal"},{4,"between","Between"},{5,"outside","Outside"}},
      .section="Condition", .tooltip=kParticle3DConditionComparisonHelp});
  result.push_back({.id=kParticle3DConditionCombine, .label="Combine Mode", .type=PropertyType::string, .options={{0,"and","And"},{1,"or","Or"},
      {2,"xor","Xor"},{3,"not","Not"}}, .section="Condition", .tooltip=kParticle3DConditionCombineHelp});
  result.push_back({.id=kParticle3DConditionBypass, .label="Bypass", .type=PropertyType::boolean, .section="Condition", .tooltip=kParticle3DConditionBypassHelp});
  result.push_back({.id=kParticle3DGridChange, .label="Change", .type=PropertyType::string, .options={{0,"distance","Distance"},
      {1,"time","Time"}}, .section="Grid Flow", .tooltip=kParticle3DGridChangeHelp});
  result.push_back({.id=kParticle3DGridPlane, .label="Plane", .type=PropertyType::string, .options={{0,"any","Any"},{1,"xy","XY"},
      {2,"yz","YZ"},{3,"xz","XZ"}}, .section="Grid Flow", .tooltip=kParticle3DGridPlaneHelp});
  result.push_back({.id=kParticle3DGridTurn, .label="Turn", .type=PropertyType::string, .options={{0,"both","Both Ways"},
      {1,"positive","Positive Only"},{2,"negative","Negative Only"}}, .section="Grid Flow", .tooltip=kParticle3DGridTurnHelp});
  result.push_back({.id=kParticle3DGridSnap, .label="Snap to Grid", .type=PropertyType::boolean, .section="Grid Flow",
      .tooltip=kParticle3DGridSnapHelp});
  result.push_back({.id=kParticle3DAvoidResponse, .label="On Detection", .type=PropertyType::string, .options={{0,"change_direction","Change Direction"},
      {1,"stop","Stop"},{2,"kill","Kill"}}, .section="Avoid", .tooltip=kParticle3DAvoidResponseHelp});
  result.push_back({.id=kParticle3DAvoidBlocked, .label="If No Direction Is Free", .type=PropertyType::string, .options={{0,"stop","Stop"},
      {1,"kill","Kill"},{2,"keep_going","Keep Going"}}, .section="Avoid", .tooltip=kParticle3DAvoidBlockedHelp});
  result.push_back({.id=kParticle3DAvoidOwn, .label="Own Trail", .type=PropertyType::boolean, .section="Avoid",
      .tooltip=kParticle3DAvoidOwnHelp});
  result.push_back({.id=kParticle3DConnectBlend, .label="Blend", .type=PropertyType::string, .options={{0,"normal","Normal"},{1,"add","Add"}},
      .section="Connect", .tooltip=kParticle3DConnectBlendHelp});
  result.push_back({.id=kParticle3DConnectColor, .label="Color Mode", .type=PropertyType::string, .options={{0,"particle","Particle Colors"},
      {1,"custom","Custom Color"}}, .section="Connect", .tooltip=kParticle3DConnectColorHelp});
  result.push_back({.id=kParticle3DConnectLineColor, .label="Color", .type=PropertyType::color, .section="Connect",
      .tooltip=kParticle3DConnectLineColorHelp});
  result.push_back({.id=kParticle3DConnectFade, .label="Distance Fade", .type=PropertyType::boolean, .section="Connect",
      .tooltip=kParticle3DConnectFadeHelp});
  result.push_back({.id=kParticle3DKaleidoscopeMirrorX, .label="Mirror X", .type=PropertyType::string,
      .options={{0,"off","Off"},{1,"everything","Mirror Everything"},{2,"positive","Positive Side"},{3,"negative","Negative Side"}}, .section="Kaleidoscope", .tooltip=kParticle3DKaleidoscopeMirrorHelp});
  result.push_back({.id=kParticle3DKaleidoscopeMirrorY, .label="Mirror Y", .type=PropertyType::string,
      .options={{0,"off","Off"},{1,"everything","Mirror Everything"},{2,"positive","Positive Side"},{3,"negative","Negative Side"}}, .section="Kaleidoscope", .tooltip=kParticle3DKaleidoscopeMirrorHelp});
  result.push_back({.id=kParticle3DKaleidoscopeMirrorZ, .label="Mirror Z", .type=PropertyType::string,
      .options={{0,"off","Off"},{1,"everything","Mirror Everything"},{2,"positive","Positive Side"},{3,"negative","Negative Side"}}, .section="Kaleidoscope", .tooltip=kParticle3DKaleidoscopeMirrorHelp});
  result.push_back({.id=kParticle3DKaleidoscopeRadial, .label="Radial", .type=PropertyType::string,
      .options={{0,"off","Off"},{1,"everything","Everything"},{2,"wedge","Wedge"}}, .section="Kaleidoscope",
      .tooltip=kParticle3DKaleidoscopeRadialHelp});
  result.push_back({.id=kParticle3DKaleidoscopeAxis, .label="Axis", .type=PropertyType::string,
      .options={{0,"x","X"},{1,"y","Y"},{2,"z","Z"}}, .section="Kaleidoscope", .tooltip=kParticle3DKaleidoscopeAxisHelp});
  result.push_back({.id=kParticle3DKaleidoscopeAlternate, .label="Alternate Reflection", .type=PropertyType::boolean,
      .section="Kaleidoscope", .tooltip=kParticle3DKaleidoscopeAlternateHelp});
  result.push_back({.id=kParticle3DAvoidTrails, .label="Avoid Trails", .type=PropertyType::boolean, .section="Avoid",
      .tooltip=kParticle3DAvoidTrailsHelp});
  result.push_back({.id=kParticle3DSurfaceMovement, .label="Follow Surface Movement", .type=PropertyType::boolean,
      .section="Follow Surface", .tooltip=kParticle3DSurfaceMovementHelp});
  result.push_back({.id=kParticle3DSurfaceSeparate, .label="Separate", .type=PropertyType::boolean,
      .section="Follow Surface", .tooltip=kParticle3DSurfaceSeparateHelp});
  result.push_back({.id=kParticle3DFormOperation, .label="Operation", .type=PropertyType::string, .options={{0,"surface","Surface"},
      {1,"polygon_centers","Polygon Centers"},{2,"edges","Edges"},{3,"vertices_random","Vertices Random"},
      {4,"vertices_ordered","Vertices Ordered"},{5,"vertices_ordered_random","Vertices Ordered Random"}}, .section="Form",
      .tooltip=kParticle3DFormOperationHelp});
  result.push_back({.id=kParticle3DFormDistribution, .label="Distribution", .type=PropertyType::string, .options={{0,"even","Even"},
      {1,"random","Random"}}, .section="Form", .tooltip=kParticle3DFormDistributionHelp});
  result.push_back({.id=kParticle3DFormApproach, .label="Approach", .type=PropertyType::string, .options={{0,"time","Time"},
      {1,"speed","Particle Speed"}}, .section="Form", .tooltip=kParticle3DFormApproachHelp});
  result.push_back({.id=kParticle3DFormArrival, .label="On Arrival", .type=PropertyType::string, .options={{0,"hold","Hold"},
      {1,"release","Release"},{2,"kill","Kill"}}, .section="Form", .tooltip=kParticle3DFormArrivalHelp});
  result.push_back({.id=kParticle3DFormBraking, .label="Braking", .type=PropertyType::boolean, .section="Form",
      .tooltip=kParticle3DFormBrakingHelp});
  result.push_back({.id=kParticle3DFormAlign, .label="Align to Normal", .type=PropertyType::boolean, .section="Form",
      .tooltip=kParticle3DFormAlignHelp});
  result.push_back({.id=kParticle3DChangeTarget, .label="Target Group", .type=PropertyType::string, .section="Change Group", .tooltip=kParticle3DChangeTargetHelp});
  result.push_back({.id=kParticle3DOverrideAppearance, .label="Override Appearance", .type=PropertyType::boolean, .section="Particles",
      .tooltip=kParticle3DOverrideAppearanceHelp});
  result.push_back({.id=kParticle3DShape, .label="Type", .type=PropertyType::string, .options={{0,"point","Point"},{1,"disc","Disc"},{2,"glow","Glow"},{3,"card","Card"},{4,"sprite","Sprite"},
      {5,"oriented_sprite","Oriented Sprite"},{6,"streak","Streak"},{7,"splat","Splat"},{8,"object","Object"}}, .section="Particles",
      .tooltip="Footprint of the particles this emitter births, or of a group's members when it overrides appearance. Point conserves subpixel energy; Disc has an antialiased edge; Glow is a soft HDR falloff; Card is a flat square with Size as its edge that turns with the particle's orientation (Rotation Variation, Spin and Align), seen edge-on as it tumbles. Sprite draws the artwork of a Sprite object nested in this emitter or group, upright and facing the camera, turned in the image plane with the particle's orientation; Oriented Sprite draws it on the Card's square, so it tilts and tumbles in 3D. With several Sprite objects, Pick chooses one per particle. Without a Sprite object both draw a plain square. Color tints the artwork (white keeps its colors). Streak stretches each particle back along its direction of travel by Streak Length, with Size as its width, for sparks, rain and speed trails. Splat draws each particle as a 3D Gaussian: particles born on a Gaussian Splat (Object emitter, Emit From Splats) keep their splat's shape, turn, color and opacity, so the capture looks as captured at birth; Size over Life and Size Variation scale it and Opacity and Color over Life apply on top. Other particles draw as Points. Object makes each particle a copy of a 3D object nested in this emitter or group (a 3D primitive, a glTF model or an extruded shape), scaled so its longest edge is Size and turned with the particle's orientation; with several objects, Pick chooses one per particle, and Color multiplies the object's own color (white keeps it). The path tracer renders the copies as real geometry with light, shadows and reflections; everywhere else they draw as Discs. Samples the current frame without resimulation."});
  result.push_back({.id=kParticle3DSpritePick, .label="Pick", .type=PropertyType::string, .options={{0,"iterate","Iterate"},{1,"random","Random"}},
      .section="Particles", .tooltip=kParticle3DSpritePickHelp});
  result.push_back({.id=kParticle3DBlend, .label="Blend", .type=PropertyType::string, .options={{0,"normal","Normal"},{1,"add","Add"}}, .section="Particles",
      .tooltip="Normal absorbs particles behind it according to Opacity. Add emits without absorbing, while Normal particles in front attenuate it. Samples the current frame without resimulation."});
  result.push_back({.id=kParticle3DColor, .label="Color", .type=PropertyType::color, .section="Particles", .tooltip="Emitted color of the particles this emitter births, or of a group's members when it overrides appearance. Click to open the color picker or drag to sample the screen. Alpha multiplies Opacity. Samples the current frame without resimulation."});
  result.push_back({.id=kParticle3DCastShadows, .label="Cast Shadows", .type=PropertyType::boolean, .section="Particles",
      .tooltip=kParticle3DCastShadowsHelp});
  result.push_back({.id=kParticle3DReceiveShadows, .label="Receive Shadows", .type=PropertyType::boolean, .section="Particles",
      .tooltip=kParticle3DReceiveShadowsHelp});
  result.push_back({.id=kParticle3DFog, .label="Depth Fog", .type=PropertyType::boolean, .section="Render", .tooltip=kParticle3DFogHelp});
  result.push_back({.id=kParticle3DFogColor, .label="Fog Color", .type=PropertyType::color, .section="Render", .tooltip=kParticle3DFogColorHelp});
  result.push_back({.id=kParticle3DMotionBlur, .label="Motion Blur", .type=PropertyType::boolean, .section="Render", .tooltip=kParticle3DMotionBlurHelp});
  result.push_back({.id=kParticle3DVisibility, .label="Visibility", .type=PropertyType::boolean, .section="Render", .tooltip=kParticle3DVisibilityHelp});
  result.push_back({.id=kParticle3DCache, .label="Use Cache", .type=PropertyType::boolean, .section="Render", .tooltip=kParticle3DCacheHelp});
  result.push_back({.id=kParticle3DCacheRetime, .label="Retime", .type=PropertyType::string, .options={{0,"off","Off"},{1,"speed","Speed"},
      {2,"frame","Frame"}}, .section="Render", .tooltip=kParticle3DCacheRetimeHelp});
  result.push_back({.id=kParticle3DCacheOutside, .label="Outside Range", .type=PropertyType::string, .options={{0,"hold","Hold"},
      {1,"loop","Loop"},{2,"hide","Hide"}}, .section="Render", .tooltip=kParticle3DCacheOutsideHelp});
  for (const auto& spec : kParticle3DNumbers) {
    // Variations and Inherit Velocity are stored as fractions and shown as percentages; angles in degrees.
    // Grid Flow's angle variations are degrees.
    const bool turn_variation=spec.id=="particles3d.grid_heading_variation" || spec.id=="particles3d.grid_pitch_variation" ||
        spec.id=="particles3d.branch_angle_variation" || spec.id=="particles3d.branch_roll_variation";
    // Follow Surface's Offset Variation is document pixels and its Adhesion Variation an acceleration.
    const bool pixel_variation=spec.id=="particles3d.surface_offset_variation" || spec.id=="particles3d.form_offset_variation" ||
        spec.id=="particles3d.surface_adhesion_variation";
    const bool percent=(spec.id.ends_with("_variation") && !turn_variation && !pixel_variation) || spec.id=="particles3d.inherit_velocity" ||
        spec.id=="particles3d.bounce" || spec.id=="particles3d.friction" || spec.id=="particles3d.speed_scale" || spec.id=="particles3d.align_strength" || spec.id=="particles3d.follow_strength" ||
        spec.id=="particles3d.flock_alignment" || spec.id=="particles3d.condition_chance" || spec.id=="particles3d.fog_amount" ||
        spec.id=="particles3d.light_response" || spec.id=="particles3d.roundness" || spec.id=="particles3d.translucency" ||
        spec.id=="particles3d.shadow_density" || spec.id=="particles3d.cache_speed" ||
        spec.id=="particles3d.grid_heading_chance" || spec.id=="particles3d.grid_pitch_chance" ||
        spec.id=="particles3d.grid_constrain" || spec.id=="particles3d.surface_pull" || spec.id=="particles3d.surface_friction" ||
        spec.id=="particles3d.form_strength" || spec.id=="particles3d.form_color" || spec.id=="particles3d.form_align_strength" || spec.id=="particles3d.spacing_jitter";
    const bool acceleration=spec.id=="particles3d.repel_strength" || spec.id=="particles3d.flock_separation" ||
        spec.id=="particles3d.flock_cohesion" || spec.id=="particles3d.surface_adhesion" ||
        spec.id=="particles3d.surface_adhesion_variation";
    const bool angle=spec.id=="particles3d.spread" || spec.id.starts_with("particles3d.shutter_") ||
        spec.id=="particles3d.grid_heading" || spec.id=="particles3d.grid_pitch" ||
        spec.id=="particles3d.grid_heading_variation" || spec.id=="particles3d.grid_pitch_variation" ||
        spec.id=="particles3d.avoid_turn_angle" || spec.id.starts_with("particles3d.branch_angle") ||
        spec.id.starts_with("particles3d.branch_roll");
    result.push_back({.id=spec.id, .label=spec.label, .type=PropertyType::number,
        .minimum=spec.minimum, .maximum=spec.maximum, .step=1, .decimals=spec.integral?0:percent?1:2,
        .display_scale=percent?100.:1., .unit=percent?"%":angle?"°":spec.id=="particles3d.spin_rate"?"°/s":spec.id=="particles3d.kill_rate"?" /s":spec.id=="particles3d.lifetime" || spec.id.starts_with("particles3d.emission_") ||
            spec.id=="particles3d.burst_interval" || spec.id=="particles3d.kill_age" || spec.id=="particles3d.streak_length" || spec.id=="particles3d.trail_length" || spec.id=="particles3d.grid_time" || spec.id=="particles3d.form_time"?" s":
            spec.id=="particles3d.speed" || spec.id=="particles3d.speed_minimum" || spec.id=="particles3d.speed_maximum" ||
            spec.id=="particles3d.speed_target" || spec.id=="particles3d.kill_minimum" || spec.id=="particles3d.kill_maximum" || spec.id=="particles3d.follow_speed" || spec.id=="particles3d.form_min_speed"?" px/s":acceleration?" px/s²":
            spec.id=="particles3d.repel_radius" || spec.id=="particles3d.flock_radius" ||
            spec.id=="particles3d.grid_distance" || spec.id=="particles3d.grid_cell" ||
            spec.id=="particles3d.avoid_distance" || spec.id=="particles3d.avoid_thickness" ||
            spec.id=="particles3d.connect_distance" || spec.id=="particles3d.connect_min_distance" ||
            spec.id=="particles3d.connect_width" || spec.id=="particles3d.connect_fade_start" ||
            spec.id=="particles3d.surface_distance" || spec.id=="particles3d.surface_offset" || pixel_variation ||
            spec.id=="particles3d.form_brake_distance" || spec.id=="particles3d.form_tolerance" || spec.id=="particles3d.form_offset" ||
            spec.id=="particles3d.form_align_distance" ||
            spec.id=="particles3d.object_spacing" || spec.id=="particles3d.spacing"?" px":"", .section="3D Particles", .tooltip=spec.tooltip});
  }
}
} // namespace vecto::core
