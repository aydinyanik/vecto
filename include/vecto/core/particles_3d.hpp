#pragma once

#include "vecto/core/color.hpp"
#include "vecto/core/material.hpp"
#include "vecto/core/trim_intent.hpp"
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;
struct Uuid;
struct Particle3DIntent;
[[nodiscard]] bool is_particle_3d_target(const Document&,const Uuid&) noexcept;
[[nodiscard]] bool is_particle_3d_system(const Document&,const Uuid&) noexcept;
// The Conditions enclosing a 3D particle object inside its system, outermost first (4.3).
[[nodiscard]] std::vector<Uuid> particle_3d_condition_chain(const Document&,const Uuid&);
// A Condition's test as the Object Manager and the operators' Applies When line show it, for
// example "Life > 50%" or "Position Y between 0–100 px · 30%".
[[nodiscard]] std::string particle_3d_condition_test_text(const Particle3DIntent&);
// The Object Manager detail of a Condition: its test, led by its Combine Mode when that is
// not And ("or Speed < 20 px/s"; "not …" outside other Conditions too), or "bypassed".
[[nodiscard]] std::string particle_3d_condition_text(const Document&,const Uuid& condition);
// Where an operator acts, from its enclosing Conditions: "Life > 50% and Position Y > 0 px";
// empty without Conditions.
[[nodiscard]] std::string particle_3d_applies_when(const Document&,const Uuid& node);
// Structural role of a dedicated particle hierarchy object. These records never
// produce vector instances or enter the 2D Particle System / PhysicsWorker.
// Appearance belongs to the Emitter that births a particle; a Group may override it
// (particles-3d.md 4.1, decision D5). Collide, Speed, Kill, Spin, Align and Follow Path are
// particle operators (7.4), as are Grid Flow, Avoid and Follow Surface. A Sprite holds the artwork that Sprite and Oriented Sprite
// particles draw (8.3). Repel and Flock are neighbour operators (7.4). A Condition gates the
// operators nested in it per particle; Change Group moves particles to another group (4.3).
enum class Particle3DRole : std::uint8_t { system, emitter, group, collide, speed, kill, spin, align, follow, sprite, trail, repel, flock,
    condition, change_group, grid_flow, avoid, connect, kaleidoscope, surface_follow, form };
[[nodiscard]] constexpr bool particle_3d_emitter(Particle3DRole role) { return role==Particle3DRole::emitter; }
// Per-particle operators a Condition can gate (4.3, 7.4), including Conditions themselves.
[[nodiscard]] constexpr bool particle_3d_operator(Particle3DRole role) {
  return role==Particle3DRole::collide || role==Particle3DRole::speed || role==Particle3DRole::kill || role==Particle3DRole::spin ||
      role==Particle3DRole::align || role==Particle3DRole::follow || role==Particle3DRole::repel || role==Particle3DRole::flock ||
      role==Particle3DRole::condition || role==Particle3DRole::change_group || role==Particle3DRole::grid_flow ||
      role==Particle3DRole::avoid || role==Particle3DRole::surface_follow || role==Particle3DRole::form;
}
[[nodiscard]] constexpr bool particle_3d_has_appearance(Particle3DRole role) {
  return role==Particle3DRole::emitter || role==Particle3DRole::group;
}
enum class Particle3DBlend : std::uint8_t { normal, add };
inline constexpr std::string_view kParticle3DBlend = "particles3d.look_blend";
inline constexpr std::array<std::string_view,2> kParticle3DBlends{"normal", "add"};
// Card is a flat square in the particle's local XY plane, turned by its orientation (7.1).
// Sprite draws the artwork of a nested Sprite object facing the camera; Oriented Sprite
// draws it on the Card's square (8.3). Streak is a capsule from the particle back along its
// velocity (Streak Length seconds of travel, at most Max Length pixels). Object makes every
// particle a copy of a 3D object nested in the appearance owner (8.7): the path tracer renders
// the copies as geometry; every other renderer draws them as Discs.
enum class Particle3DShape : std::uint8_t { point, disc, glow, card, sprite, oriented_sprite, streak, splat, object };
inline constexpr std::string_view kParticle3DShape = "particles3d.look_shape";
inline constexpr std::array<std::string_view,9> kParticle3DShapes{"point", "disc", "glow", "card", "sprite", "oriented_sprite", "streak", "splat",
    "object"};
[[nodiscard]] constexpr bool particle_3d_textured(Particle3DShape shape) {
  return shape==Particle3DShape::sprite || shape==Particle3DShape::oriented_sprite;
}
// Types whose particles pick one of several objects nested in the appearance owner (Pick, Seed).
[[nodiscard]] constexpr bool particle_3d_picks(Particle3DShape shape) {
  return particle_3d_textured(shape) || shape==Particle3DShape::object;
}
// Which frame of a Sprite object a particle shows (8.3): its direct children are the frames.
enum class Particle3DSpriteTiming : std::uint8_t { play_once, loop, random_loop, random_frame, frame_by_age };
inline constexpr std::string_view kParticle3DSpriteTiming = "particles3d.sprite_timing";
inline constexpr std::array<std::string_view,5> kParticle3DSpriteTimings{"play_once", "loop", "random_loop", "random_frame", "frame_by_age"};
inline constexpr std::string_view kParticle3DSpriteTimingHelp = "Which frame each particle shows. Every object nested directly in this Sprite is one frame, top to bottom. Play Once plays the frames from the particle's birth, one per document frame, and holds the last; Loop repeats them; Random Loop repeats them from a random frame per particle; Random Frame shows one random frame for the whole life; Frame by Age plays all frames once over each particle's lifespan. Render-only, without resimulation; Step animation switches at the current frame.";
// Which Sprite object of the appearance owner each particle shows (8.3), picked like Cloner
// children: Iterate cycles them top to bottom in birth order, Random picks one per particle.
enum class Particle3DSpritePick : std::uint8_t { iterate, random };
inline constexpr std::string_view kParticle3DSpritePick = "particles3d.sprite_pick";
inline constexpr std::array<std::string_view,2> kParticle3DSpritePicks{"iterate", "random"};
inline constexpr std::string_view kParticle3DSpritePickHelp =
    "How each particle picks one of the objects nested directly in this Emitter or Group, like a Cloner picks its children: "
    "the Sprite objects for the Sprite types, the 3D objects for the Object type. Iterate cycles through them top to bottom "
    "in birth order; Random picks one per particle from its identity and Seed. Each Sprite keeps its own frames and Timing. "
    "Fixed for the particle's whole life; render-only, without resimulation; Step animation switches at the current frame.";
// Trail object (P3D-004): a ribbon through each member particle's recent positions, its
// width, opacity and colour shaped from the head (0) to the tail (1).
enum class Particle3DTrailColor : std::uint8_t { particle, gradient };
inline constexpr std::string_view kParticle3DTrailColor = "particles3d.trail_color_mode";
inline constexpr std::array<std::string_view,2> kParticle3DTrailColors{"particle", "gradient"};
inline constexpr std::string_view kParticle3DTrailColorHelp = "Where the trail's colour comes from. Particle × Gradient tints each particle's own colour (with its Hue Variation and Color over Life) by the Color along Trail gradient; Gradient uses the gradient alone. Render-only, without resimulation; Step animation switches at the current frame.";
inline constexpr std::string_view kParticle3DTrailBlend = "particles3d.trail_blend";
inline constexpr std::string_view kParticle3DTrailBlendHelp = "How the trail combines with what is behind it. Add emits light without covering anything, so overlapping trails brighten; Normal covers what is behind it by its opacity. Render-only, without resimulation; Step animation switches at the current frame.";
// Connect object (particles-3d.md 8.9): render-only lines between nearby particles of its scope.
enum class Particle3DConnectColor : std::uint8_t { particle, custom };
inline constexpr std::string_view kParticle3DConnectColor = "particles3d.connect_color_mode";
inline constexpr std::array<std::string_view,2> kParticle3DConnectColors{"particle", "custom"};
inline constexpr std::string_view kParticle3DConnectColorHelp = "Where the line colour comes from. Particle Colors blends from one end's particle colour to the other's, including Hue Variation and Color over Life. Custom Color draws every line in Color. Changing it never resimulates. Step animation switches at the key.";
inline constexpr std::string_view kParticle3DConnectBlend = "particles3d.connect_blend";
inline constexpr std::string_view kParticle3DConnectBlendHelp = "How the lines combine with what is behind them. Add emits light without covering anything, so crossing lines brighten; Normal covers what is behind by the line's opacity. Changing it never resimulates. Step animation switches at the key.";
inline constexpr std::string_view kParticle3DConnectLineColor = "particles3d.connect_color";
inline constexpr std::string_view kParticle3DConnectLineColorHelp = "Colour of every line when Color Mode is Custom Color. Alpha scales the line opacity. Click to open the color picker or drag to sample the screen. Animatable; never resimulates.";
inline constexpr std::string_view kParticle3DConnectFade = "particles3d.connect_fade";
inline constexpr std::string_view kParticle3DConnectFadeHelp = "Fade each line out as its length grows from Fade Start to Connection Distance, so lines appear and disappear smoothly instead of popping as particles move apart. Off, every line within Connection Distance draws at full opacity. Step animation switches at the key.";
// Most lines one particle can have per Connect object.
inline constexpr double kParticle3DConnectMaximum = 16;
// Kaleidoscope object (particles-3d.md 8.10): render-only symmetry copies of the bodies, Trails
// and Connect lines of its scope, placed by the object's transform. Per axis, Mirror Everything
// reflects every particle across the object's plane; Positive or Negative Side keeps that side
// and replaces the other with its reflection. Radial repeats around the object's Z axis.
enum class Particle3DKaleidoscopeMirror : std::uint8_t { off, everything, positive, negative };
inline constexpr std::array<std::string_view,4> kParticle3DKaleidoscopeMirrors{"off", "everything", "positive", "negative"};
enum class Particle3DKaleidoscopeRadial : std::uint8_t { off, everything, wedge };
inline constexpr std::array<std::string_view,3> kParticle3DKaleidoscopeRadials{"off", "everything", "wedge"};
inline constexpr std::string_view kParticle3DKaleidoscopeMirrorX = "particles3d.kaleidoscope_mirror_x";
inline constexpr std::string_view kParticle3DKaleidoscopeMirrorY = "particles3d.kaleidoscope_mirror_y";
inline constexpr std::string_view kParticle3DKaleidoscopeMirrorZ = "particles3d.kaleidoscope_mirror_z";
inline constexpr std::string_view kParticle3DKaleidoscopeMirrorHelp = "Symmetry across the Kaleidoscope's plane at right angles to this axis, through its centre. Mirror Everything adds a reflection of every particle, Trail and line. Positive Side keeps only what is on the axis's positive side and fills the other side with its reflection; Negative Side keeps the negative side. Particles crossing the plane are cut exactly at it. Move or rotate the Kaleidoscope object to place the plane. Changing it never resimulates. Step animation switches at the key.";
inline constexpr std::string_view kParticle3DKaleidoscopeRadial = "particles3d.kaleidoscope_radial";
inline constexpr std::string_view kParticle3DKaleidoscopeRadialHelp = "Copies repeated around the Kaleidoscope's Axis (Z by default, pointing at the camera in a front view), after the mirrors. Everything turns whole copies of every particle by equal steps. Wedge keeps only the slice between the next axis and the first step and repeats that slice all the way round, like a real kaleidoscope. Changing it never resimulates. Step animation switches at the key.";
enum class Particle3DKaleidoscopeAxis : std::uint8_t { x, y, z };
inline constexpr std::array<std::string_view,3> kParticle3DKaleidoscopeAxes{"x", "y", "z"};
inline constexpr std::string_view kParticle3DKaleidoscopeAxis = "particles3d.kaleidoscope_axis";
inline constexpr std::string_view kParticle3DKaleidoscopeAxisHelp = "The Kaleidoscope axis the radial copies turn around, through its centre. Z points at the camera in a front view, so the copies turn flat in the picture like a classic kaleidoscope; Y turns them around the vertical axis and X around the horizontal one, so the copies wrap around in depth. Wedge's slice starts from the next axis in X, Y, Z order (Y for X, Z for Y, X for Z). Changing it never resimulates. Step animation switches at the key.";
inline constexpr std::string_view kParticle3DKaleidoscopeAlternate = "particles3d.kaleidoscope_alternate";
inline constexpr std::string_view kParticle3DKaleidoscopeAlternateHelp = "Mirror every other radial copy instead of only turning it, so neighbouring copies meet as reflections without a visible edge. With an odd Sectors count one boundary has two unmirrored copies meeting. Changing it never resimulates. Step animation switches at the key.";
// Most radial copies per Kaleidoscope; most copies and cutting planes of one stacked chain.
inline constexpr double kParticle3DKaleidoscopeSectors = 16;
inline constexpr std::size_t kParticle3DKaleidoscopeCopies = 1024, kParticle3DKaleidoscopePlanes = 16;
// Points of a trail's position history; at most 127 segments are drawn (tiles.comp).
inline constexpr double kParticle3DTrailMaximumPoints = 128;
[[nodiscard]] inline std::string particle_trail_stop_property(const Uuid& stop, std::string_view field) {
  return "particles3d.trail_gradient.stop." + stop.text() + "." + std::string(field);
}
inline constexpr std::string_view kParticle3DColor = "particles3d.look_color";
[[nodiscard]] inline std::string particle_look_stop_property(const Uuid& stop, std::string_view field) {
  return "particles3d.look_life.stop." + stop.text() + "." + std::string(field);
}
inline constexpr std::string_view kParticle3DOverrideAppearance = "particles3d.override_appearance";
inline constexpr std::string_view kParticle3DOverrideAppearanceHelp = "Use this group's appearance for every member instead of the appearance of the emitter that birthed it. Members are particles of emitters inside this group. Step animation switches at the current frame without resimulation; off uses each emitter's appearance.";
// Shadows (particles-3d.md 8.6, P3D-006 B): an Emitter's or overriding Group's particles cast into
// and read their 3D Layer's light-space shadow grid.
inline constexpr std::string_view kParticle3DCastShadows = "particles3d.cast_shadows";
inline constexpr std::string_view kParticle3DCastShadowsHelp = "Whether these particles block the 3D Layer's Area Lights: they darken each other, the layer's other particles, Gaussian Splats, Shadow Catchers and meshes behind them, as a soft density shadow. Works at any Light Response, so unlit smoke still casts. Add-blended Looks are light, not matter, and never cast; Trails do not cast. Step animation switches at the current frame without resimulation.";
inline constexpr std::string_view kParticle3DReceiveShadows = "particles3d.receive_shadows";
inline constexpr std::string_view kParticle3DReceiveShadowsHelp = "Whether lit particles are darkened where the 3D Layer's particles and Gaussian Splats block an Area Light. Each particle takes one shadow value, so a large Card crossing a shadow edge is lit or shadowed as a whole. Needs Light Response above 0%. Step animation switches at the current frame without resimulation.";
// One Emitter object with modes (decision D6). Dimensions live in the emitter's local frame.
enum class Particle3DEmitterShape : std::uint8_t { point, line, rectangle, disc, sphere, box, shape, particles, image, object };
inline constexpr std::string_view kParticle3DEmitterShape = "particles3d.emitter_shape";
inline constexpr std::array<std::string_view,10> kParticle3DEmitterShapes{"point", "line", "rectangle", "disc", "sphere", "box", "shape", "particles", "image", "object"};
inline constexpr std::string_view kParticle3DEmitterShapeHelp = "Where new particles are born, in the emitter's local frame. Point: one location. Line: along Width on local X. Rectangle and Disc: in the local XY plane. Sphere and Box: in 3D. Shape: on the vector shapes, text and generated geometry (Cloners, Booleans, modifiers) nested inside this emitter, in their own planes; it emits nothing without them. Particles: from the particles of the Source, spawned as Emission and the spawn Condition decide. Image: over the picked Source image or paint layer, where it stands, denser where the Image Weight is higher. Object: on the picked Source glTF model, where it stands and as its animation poses it, by Object Emit. Velocity points outward from the emitter centre, from the shape's outline and centre, from the model's surface, or along the parent particle's travel. Step animation applies to births from that simulation step onward.";
[[nodiscard]] constexpr bool particle_3d_flat(Particle3DEmitterShape shape) {
  return shape==Particle3DEmitterShape::rectangle || shape==Particle3DEmitterShape::disc || shape==Particle3DEmitterShape::shape;
}
[[nodiscard]] constexpr bool particle_3d_solid(Particle3DEmitterShape shape) {
  return shape==Particle3DEmitterShape::sphere || shape==Particle3DEmitterShape::box;
}
// Where births line up (4.2): Random places each birth independently; Even spaces them
// Spacing apart along a Line or an outline (Stroke), with Jitter, and with Shape Particles
// spawns one every Spacing of the parent particle's travel.
enum class Particle3DDistribution : std::uint8_t { random, even };
inline constexpr std::string_view kParticle3DDistribution = "particles3d.distribution";
inline constexpr std::array<std::string_view,2> kParticle3DDistributions{"random", "even"};
inline constexpr std::string_view kParticle3DDistributionHelp = "How births spread along a Line, a Rectangle, Disc or Shape outline (Emit From Stroke) or, with Shape Particles, along each Source particle's path. Random places every birth independently, so some land close together and others leave gaps. Even splits the length into points Spacing apart, each moved by up to Jitter, so no two births are closer than Spacing x (1 - Jitter): a Burst births once on every point, Always and Start to End visit the points in a shuffled order that never puts two births in a row side by side. With Shape Particles, Even spawns once every Spacing of the parent's travel in place of Birth Rate and Burst Count, so spawns stay evenly spaced when the parent speeds up or slows down. Other shapes ignore it. Step animation applies to births from that simulation step onward.";
// Even births (4.2) on a Line or outline are capped at this many points.
inline constexpr std::uint32_t kParticle3DEvenPoints = 65536;
// True when the Even Distribution and Branches apply: a Line, an outline (Stroke) or Shape
// Particles; Branches also on Object Edges.
[[nodiscard]] constexpr bool particle_3d_lined(Particle3DEmitterShape shape, bool stroke) {
  return shape==Particle3DEmitterShape::line || shape==Particle3DEmitterShape::particles ||
      ((shape==Particle3DEmitterShape::rectangle || shape==Particle3DEmitterShape::disc || shape==Particle3DEmitterShape::shape) && stroke);
}
// Fill/Volume or Stroke/Surface: flat shapes label the two values Fill and Stroke, solids
// Volume and Surface. Point and Line ignore it.
enum class Particle3DEmitFrom : std::uint8_t { fill, stroke };
inline constexpr std::string_view kParticle3DEmitFrom = "particles3d.emit_from";
inline constexpr std::array<std::string_view,2> kParticle3DEmitFroms{"fill", "stroke"};
inline constexpr std::string_view kParticle3DEmitFromHelp = "Rectangle, Disc and Shape: Fill emits over the area (each nested shape by its own fill rule), Stroke along the outline (open paths too). A nested 3D Spline that is not flat has no fill: Stroke emits along it in 3D. Sphere and Box: Volume emits inside, Surface on the boundary (Box faces by area). Point and Line ignore it. Step animation applies to births from that simulation step onward.";
// When an Emitter births (4.2): Always at Birth Rate, Start to End at Birth Rate inside
// the Emission Start/End window, or Burst Count particles at once at Emission Start.
enum class Particle3DEmission : std::uint8_t { always, interval, burst };
inline constexpr std::string_view kParticle3DEmission = "particles3d.emission";
inline constexpr std::array<std::string_view,3> kParticle3DEmissions{"always", "interval", "burst"};
inline constexpr std::string_view kParticle3DEmissionHelp = "When this emitter births particles. Always emits at Birth Rate for the whole simulation, including Pre-roll. Start to End emits at Birth Rate from Emission Start until Emission End. Burst births Burst Count particles at once at Emission Start, repeating every Burst Interval until Emission End when the interval is above zero. With Shape Particles each Source particle spawns this way while it passes the Condition (see Condition). Births already made keep living; Step animation switches at the integration step.";
// Initial velocity direction (4.2): Outward follows the shape's normal at the birth point
// (outline/face normal on Stroke/Surface, away from the centre inside), Inward reverses
// it, Inward and Outward picks either, Emitter Axis is local +Z and Random is uniform.
enum class Particle3DDirection : std::uint8_t { outward, inward, both, axis, random };
inline constexpr std::string_view kParticle3DDirection = "particles3d.direction";
inline constexpr std::array<std::string_view,5> kParticle3DDirections{"outward", "inward", "both", "axis", "random"};
inline constexpr std::string_view kParticle3DDirectionHelp = "Initial velocity direction. Outward follows the shape's normal where the particle is born: the outline or face normal for Stroke and Surface, away from the centre inside the shape. Inward reverses it; Inward and Outward picks either at random. Emitter Axis is the emitter's local +Z (the normal of Rectangle and Disc); Random is uniform. With Shape Particles, Outward is the parent particle's direction of travel (after the bounce on Collision). Spread widens any direction into a cone. Sampled at birth; Step animation applies to new births.";
// Emitter Shape Particles (4.2, 7.6): the Condition a Source particle must pass to spawn
// children (nil: always). A structural reference like the Source, not animated.
inline constexpr std::string_view kParticle3DSpawnCondition = "particles3d.spawn_condition";
inline constexpr std::string_view kParticle3DSpawnConditionHelp = "When Shape is Particles: a Condition of this system that each Source particle must pass to spawn new particles; without one every Source particle spawns all its life. Emission decides how many: Always spawns Birth Rate per second while it passes; Start to End does so between Emission Start and End; Burst spawns Burst Count when it starts to pass (without a Condition: when it is born), again every Burst Interval of its age while it passes. Tested at each integration step and once more at a Source particle's death when its lifespan ends (Age = lifespan, Life = 100%), so Life = 100% bursts where it dies, like a firework; children appear on the next step. Click to pick a Condition in the Object Manager, or drop one here; + creates one.";
inline constexpr std::string_view kParticle3DInheritColor = "particles3d.inherit_color";
inline constexpr std::string_view kParticle3DInheritColorHelp = "Particles take their color from their origin in place of this emitter's Color: with Shape Particles the parent particle's color (its Color, Color over Life and Hue Variation; editing the parent's look recolors the children without resimulation), with Image the color of the image where the particle is born, with Object the source's color where the particle is born: a glTF model's Material (Base Color times its base color texture at that point and the vertex color), a Solid's material color, or a 2D object's fill (Edges: its stroke; gradients follow the point). Object colors are read once from the source as authored, without its animation; textures made from live artwork are not sampled yet, so their Base Color applies. This emitter's Color over Life and Hue Variation still apply on top. Off uses this emitter's Color. Sampled at birth; Step animation applies to new births.";
// Emitter Image and Object modes (4.2): the image, paint layer, glTF model, Solid or 2D object particles are born on. A structural
// reference (the source stays drawn where it is), not animated.
inline constexpr std::string_view kParticle3DEmitterSource = "particles3d.emitter_source";
inline constexpr std::string_view kParticle3DEmitterSourceHelp = "What this emitter births particles on. Shape Image: an image or paint layer. Shape Object: a placed glTF model, posed by its animation (skin and morph targets included); a Solid, on its 3D mesh; or a 2D shape, group or other vector object, over its fill or along its outline in its own plane. The source stays drawn where it is; particles are born on it where it stands and move with it (Inherit Velocity follows its motion). Placed videos, Drawing Layers and objects holding 3D particles are not sources. Click to pick one in the Object Manager, or drop one here.";
// Image mode: how strongly each part of the image births. Alpha follows coverage,
// Luminance bright pixels and Darkness dark ones (both times coverage).
enum class Particle3DImageWeight : std::uint8_t { alpha, luminance, darkness };
inline constexpr std::string_view kParticle3DImageWeight = "particles3d.image_weight";
inline constexpr std::array<std::string_view,3> kParticle3DImageWeights{"alpha", "luminance", "darkness"};
inline constexpr std::string_view kParticle3DImageWeightHelp = "Where an Image emitter births most. Alpha: in proportion to the image's coverage, so every opaque pixel births equally and transparent ones never. Luminance: bright pixels birth more, black ones never. Darkness: dark pixels birth more, white ones never (ink on paper). Luminance and Darkness are also scaled by coverage. Sampled at the integration step; Step animation applies to new births.";
// Object mode (4.2): which part of the model births. Surface by area (outward along the face
// normal), Edges by length (each mesh edge once), Vertices one in equal share, Volume inside the
// closed meshes.
enum class Particle3DObjectEmit : std::uint8_t { surface, edges, vertices, volume, splats };
inline constexpr std::string_view kParticle3DObjectEmit = "particles3d.object_emit";
inline constexpr std::array<std::string_view,5> kParticle3DObjectEmits{"surface", "edges", "vertices", "volume", "splats"};
inline constexpr std::string_view kParticle3DObjectEmitHelp = "Where an Object emitter births on its source. Surface: anywhere on a model's or Solid's faces (a 2D shape: its fill), evenly by area, with Outward and Normal along the face normal (2D: away from the centre in its plane). Edges: along every mesh edge of a model, the sharp edges of a Solid (faces meeting at more than 30 degrees) or the outline of a 2D shape, evenly by length. Vertices: on the mesh points of a model or Solid, each point equally often (2D shapes do not birth). Volume: inside a model's or Solid's closed meshes, as Volume Fill sets, with Outward and Normal along the nearest surface normal (a 2D shape: its fill, as Surface). Splats: one particle per splat of a picked Gaussian Splat, at its center with its shape, turn, color and opacity (draw them with Type Splat); Burst births Burst Count splats spread evenly over the capture at each burst (all of them when Burst Count is at least the splat count), the other Emission modes every splat once at the start. The capture's Crop, Min Opacity, Max Splat Size, Opacity and Splat Size apply at birth. Births follow the model's animation, skin and morph targets at their birth time, and an animated Solid or shape as sampled at each simulation step. Step animation applies to births from that simulation step onward.";
// Object Volume births (4.2): Random Exact uniform inside the meshes, Random Fast uniform in the
// voxel cells whose centre is inside (up to one cell off the surface), Grid on the lattice
// points inside, Grid Spacing apart.
enum class Particle3DObjectFill : std::uint8_t { random_exact, random_fast, grid };
inline constexpr std::string_view kParticle3DObjectFill = "particles3d.object_fill";
inline constexpr std::array<std::string_view,3> kParticle3DObjectFills{"random_exact", "random_fast", "grid"};
inline constexpr std::string_view kParticle3DObjectFillHelp = "How an Object emitter with Emit From Volume fills its source's closed meshes. Random Exact: anywhere inside, evenly by volume, tested against the surface for every birth. Random Fast: anywhere in the small cubes (voxels) whose centre is inside, cheaper on detailed models, but near the surface births can land up to one voxel outside or leave a thin gap. Grid: only on the points of a regular 3D lattice, Grid Spacing apart, that lie inside, each point equally often. Overlapping meshes count once; open meshes have no clear inside. Step animation applies to births from that simulation step onward.";
// Emitter Shape Particles: the Particle Group, the System or another Emitter whose particles
// spawn children. A structural reference like the Change Group target, not animated.
inline constexpr std::string_view kParticle3DEventSource = "particles3d.event_source";
inline constexpr std::string_view kParticle3DEventSourceHelp = "Particles that spawn new particles when Shape is Particles: the members of this Particle Group (and of groups nested in it), the particles of another Emitter that are still in its own group (not those a Change Group moved), or every particle of the system when empty or set to the system. An emitter never spawns from its own particles. Click to pick a group or emitter in the Object Manager, or drop one here.";
// Collide operator (7.4): particles hit a Plane, Box, Sphere or Capsule in the Collide
// object's local frame. Outside keeps them out of a solid, Inside keeps them in it.
enum class Particle3DColliderShape : std::uint8_t { plane, box, sphere, capsule };
inline constexpr std::string_view kParticle3DColliderShape = "particles3d.collide_shape";
inline constexpr std::array<std::string_view,4> kParticle3DColliderShapes{"plane", "box", "sphere", "capsule"};
inline constexpr std::string_view kParticle3DColliderShapeHelp = "Surface the particles of this system collide with, in the Collide object's local frame. Plane is an endless floor through the object's origin: particles stay above it (local -Y, up on the canvas); rotate the object to tilt it or make a wall. Box, Sphere and Capsule (along local Y) are solids sized below. Moving, rotating or animated colliders push particles. Step animation switches at the integration step.";
enum class Particle3DCollideSide : std::uint8_t { outside, inside };
inline constexpr std::string_view kParticle3DCollideSide = "particles3d.collide_side";
inline constexpr std::array<std::string_view,2> kParticle3DCollideSides{"outside", "inside"};
inline constexpr std::string_view kParticle3DCollideSideHelp = "Box, Sphere and Capsule: Outside keeps particles out of the solid; particles born inside move freely until they leave it. Inside keeps particles in it, like a container; particles outside move freely until they enter. A Plane always keeps particles above it. Step animation switches at the integration step.";
enum class Particle3DCollision : std::uint8_t { bounce, stick, kill };
inline constexpr std::string_view kParticle3DCollision = "particles3d.collision";
inline constexpr std::array<std::string_view,3> kParticle3DCollisions{"bounce", "stick", "kill"};
inline constexpr std::string_view kParticle3DCollisionHelp = "What a particle does when it hits the collider. Bounce reflects it using Bounce and Friction. Stick stops it at the hit point for the rest of its life. Kill removes it at once and frees its slot for new births. Step animation switches at the integration step.";
// Speed operator (7.4): changes each particle's speed along its direction at every step.
enum class Particle3DSpeedMode : std::uint8_t { limit, set, scale };
inline constexpr std::string_view kParticle3DSpeedMode = "particles3d.speed_mode";
inline constexpr std::array<std::string_view,3> kParticle3DSpeedModes{"limit", "set", "scale"};
inline constexpr std::string_view kParticle3DSpeedModeHelp = "How this operator changes the speed of its particles at each integration step, keeping their direction. Limit keeps the speed between Minimum and Maximum; Set holds every moving particle at Speed; Scale multiplies the speed by Scale every second. Particles at rest have no direction and stay at rest. Step animation switches at integration-step starts.";
// Kill operator (7.4): frees the slots of particles by Age, Speed or Region at every step.
enum class Particle3DKillMode : std::uint8_t { age, speed, region, collisions, field };
inline constexpr std::string_view kParticle3DKillMode = "particles3d.kill_mode";
inline constexpr std::array<std::string_view,5> kParticle3DKillModes{"age", "speed", "region", "collisions", "field"};
inline constexpr std::string_view kParticle3DKillModeHelp = "Which particles this operator removes at each integration step, freeing their slots for new births. Age removes particles at least Age seconds old, Speed removes particles slower than Minimum or faster than Maximum, Region removes particles inside or outside a Plane, Box, Sphere or Capsule, Collisions removes particles once they have hit Collide operators at least Collisions times, and Field dissolves particles gradually: their Fields value times Rate is their chance of dying per second. Step animation switches at integration-step starts.";
// Region Kill reuses the Collide shapes in the Kill object's local frame.
inline constexpr std::string_view kParticle3DKillShape = "particles3d.kill_shape";
inline constexpr std::string_view kParticle3DKillShapeHelp = "Region shape in the Kill object's local frame when Mode is Region. Plane splits space at the object's origin: its inside is local +Y (down on the canvas); rotate the object to tilt it. Box, Sphere and Capsule (along local Y) are solids sized below. Moving or animated regions sweep particles. Step animation switches at the integration step.";
inline constexpr std::string_view kParticle3DKillSide = "particles3d.kill_side";
inline constexpr std::string_view kParticle3DKillSideHelp = "Inside removes particles in the region, including particles that cross it during a step; Outside removes particles that are not in it. A Plane's inside is the local +Y half (below it on the canvas). Step animation switches at the integration step.";
// Spin operator (7.4): turns each particle about an axis at Rate degrees per second.
// Random is a per-particle axis fixed to the particle; X, Y and Z are the Spin object's axes.
enum class Particle3DSpinAxis : std::uint8_t { random, x, y, z };
inline constexpr std::string_view kParticle3DSpinAxis = "particles3d.spin_axis";
inline constexpr std::array<std::string_view,4> kParticle3DSpinAxes{"random", "x", "y", "z"};
inline constexpr std::string_view kParticle3DSpinAxisHelp = "Axis each particle turns about. Random gives every particle its own axis, fixed to the particle, so a cloud tumbles like confetti. X, Y and Z are the Spin object's local axes; rotate the object to turn them. Only Card particles show their orientation. Step animation switches at the integration step.";
// Align operator (7.4): turns a particle axis towards the direction of travel.
enum class Particle3DAlignAxis : std::uint8_t { x, y, z };
inline constexpr std::string_view kParticle3DAlignAxis = "particles3d.align_axis";
inline constexpr std::array<std::string_view,3> kParticle3DAlignAxes{"x", "y", "z"};
inline constexpr std::string_view kParticle3DAlignAxisHelp = "Particle axis turned towards the direction of travel. A Card lies in its local X and Y; Z is its face normal, so Z makes cards face where they fly. The turn is the shortest one, so spin about the aligned axis is kept. Particles at rest keep their orientation. Step animation switches at the integration step.";
// Follow Path operator (7.4): steers particles along the nested paths. End decides what
// happens past an open path's end in the travel direction.
enum class Particle3DFollowEnd : std::uint8_t { release, loop, kill };
inline constexpr std::string_view kParticle3DFollowEnd = "particles3d.follow_end";
inline constexpr std::array<std::string_view,3> kParticle3DFollowEnds{"release", "loop", "kill"};
// Condition (4.3): one per-particle test of the step-start state, combined with the
// enclosing Conditions' result; the operators nested inside act only where it passes.
enum class Particle3DConditionProperty : std::uint8_t { always, age, life, speed, position, velocity, collisions, collided, died, field, avoided };
inline constexpr std::string_view kParticle3DConditionProperty = "particles3d.condition_property";
inline constexpr std::array<std::string_view,11> kParticle3DConditionProperties{"always", "age", "life", "speed", "position", "velocity", "collisions", "collided", "died", "field", "avoided"};
inline constexpr std::string_view kParticle3DConditionPropertyHelp = "What this Condition tests for each particle at the start of every integration step. Chance Only passes every particle, so Chance alone picks a share. Age is seconds since birth; Life is age as a share of the particle's lifespan; Speed is document pixels per second; Position and Velocity are measured in this Condition object's own frame, so moving or rotating it moves the threshold. Collisions counts the particle's hits on Collide operators so far, up to 127. Collided passes for one step after a hit, so a Burst spawn fires on every hit. Died passes once, at the particle's death, for a Shape Particles spawn Condition; operators never see it pass. Field reads this Condition's Fields tab at the particle's position, where 100% means full influence and an empty tab reads as 100%; a spawn Condition cannot read a Field yet, so that test never passes there. Avoided passes for one step after an Avoid operator made the particle react to a Trail ahead, so the operators nested here, such as Change Group, Kill or Speed, answer a detection; a stopped particle is no longer moved by them. Step animation switches at the key.";
enum class Particle3DExtract : std::uint8_t { x, y, z, length };
inline constexpr std::string_view kParticle3DConditionExtract = "particles3d.condition_extract";
inline constexpr std::array<std::string_view,4> kParticle3DExtracts{"x", "y", "z", "length"};
inline constexpr std::string_view kParticle3DConditionExtractHelp = "Position and Velocity: which part of the vector is compared, in this Condition object's frame. X, Y and Z are its local axes (Y points down the canvas, like the artboard); Length is the distance from its origin or the speed. Step animation switches at the key.";
enum class Particle3DComparison : std::uint8_t { greater, less, equal, not_equal, between, outside };
inline constexpr std::string_view kParticle3DConditionComparison = "particles3d.condition_comparison";
inline constexpr std::array<std::string_view,6> kParticle3DComparisons{"greater", "less", "equal", "not_equal", "between", "outside"};
inline constexpr std::string_view kParticle3DConditionComparisonHelp = "How the tested value is compared. Greater Than and Less Than compare with Value; Equal and Not Equal treat values within Tolerance of Value as equal; Between passes values from Value to Value 2 inclusive, Outside the rest. Step animation switches at the key.";
enum class Particle3DCombine : std::uint8_t { and_, or_, xor_, not_ };
inline constexpr std::string_view kParticle3DConditionCombine = "particles3d.condition_combine";
inline constexpr std::array<std::string_view,4> kParticle3DCombines{"and", "or", "xor", "not"};
inline constexpr std::string_view kParticle3DConditionCombineHelp = "How this test combines with the result of the Conditions it is nested in. And passes particles that pass both; Or passes particles that pass either; Xor passes particles that pass exactly one; Not passes particles that pass the outer Conditions but fail this test. Outside other Conditions, Not inverts the test and the rest use it as it is. Step animation switches at the key.";
inline constexpr std::string_view kParticle3DConditionBypass = "particles3d.condition_bypass";
inline constexpr std::string_view kParticle3DConditionBypassHelp = "Skip this test: the operators nested in this Condition act wherever the outer Conditions pass, or on every particle outside other Conditions. Step animation switches at the key.";
// Change Group (4.3): the Particle Group of the same system its particles move to. A
// structural reference, not animated (owner decision 2026-10-30).
inline constexpr std::string_view kParticle3DChangeTarget = "particles3d.change_target";
inline constexpr std::string_view kParticle3DChangeTargetHelp = "Particle Group of this system that the particles of this operator's scope move to, when the Conditions it is nested in pass. Moved particles take that group's operators, forces and Trails, and its appearance when it overrides appearance; otherwise they keep their emitter's look. Choose with the picker or drop a Particle Group from the Object Manager. Not animatable; changing it resimulates.";
// Grid Flow (7.4): particles travel in straight segments and turn by an angle at the end of
// each one, in the Grid Flow object's frame.
enum class Particle3DGridChange : std::uint8_t { distance, time };
inline constexpr std::string_view kParticle3DGridChange = "particles3d.grid_change";
inline constexpr std::array<std::string_view,2> kParticle3DGridChanges{"distance", "time"};
inline constexpr std::string_view kParticle3DGridChangeHelp = "What decides when a particle may turn. Distance ends a segment after the particle has travelled Distance, so faster particles reach their turns sooner and the trace keeps the same shape at any speed. Time ends a segment after Time seconds, so faster particles draw longer segments. Either way the remainder carries over from step to step, independent of Tick Rate and Substeps. Step animation switches at the key.";
enum class Particle3DGridPlane : std::uint8_t { any, xy, yz, xz };
inline constexpr std::string_view kParticle3DGridPlane = "particles3d.grid_plane";
inline constexpr std::array<std::string_view,4> kParticle3DGridPlanes{"any", "xy", "yz", "xz"};
inline constexpr std::string_view kParticle3DGridPlaneHelp = "The plane of this Grid Flow object's frame that particles travel in. XY keeps them in the object's XY plane, the artboard plane for an unrotated object: a particle entering at another angle continues along the part of its direction that lies in the plane, at the same speed, and Heading turns it within the plane. YZ and XZ do the same in the other two planes. Any lets particles travel in all three dimensions: Heading turns them around the object's Z axis and Pitch tilts them towards or away from it. Rotate the object to tilt the plane. Step animation switches at the key.";
enum class Particle3DGridTurn : std::uint8_t { both, positive, negative };
inline constexpr std::string_view kParticle3DGridTurn = "particles3d.grid_turn";
inline constexpr std::array<std::string_view,3> kParticle3DGridTurns{"both", "positive", "negative"};
inline constexpr std::string_view kParticle3DGridTurnHelp = "Which way particles turn. Both picks left or right at random for every turn, which spreads traces in all directions. Positive Only always adds the angle and Negative Only always subtracts it, so with 90 degrees particles circle one way around squares. Step animation switches at the key.";
inline constexpr std::string_view kParticle3DGridSnap = "particles3d.grid_snap";
inline constexpr std::string_view kParticle3DGridSnapHelp = "Places turn points on one shared square lattice of Cell Size in this Grid Flow object's frame, so traces of different particles line up in lanes and meet at the same nodes, like tracks on a circuit board. Particles then travel only along the object's axes, turn by right angles and run a whole number of cells, about Distance long; the angle settings, Constrain and Change by Time are not used. A particle joins the lattice lines at its first turn. Moving, rotating or scaling the object moves, rotates or scales the lattice. Step animation switches at the key.";
// Avoid (7.4): particles look ahead along their direction and react before they would cross a
// Trail or enter a listed object.
enum class Particle3DAvoidResponse : std::uint8_t { change_direction, stop, kill };
inline constexpr std::string_view kParticle3DAvoidResponse = "particles3d.avoid_response";
inline constexpr std::array<std::string_view,3> kParticle3DAvoidResponses{"change_direction", "stop", "kill"};
inline constexpr std::string_view kParticle3DAvoidResponseHelp = "What a particle does when it detects a Trail or a listed object within Detection Distance ahead. Change Direction turns it onto a free direction and keeps its speed: a Grid Flow particle ends its segment early and takes one of its Grid Flow turns, any other particle turns in Turn Angle steps away from the Trail or along the object's surface. Stop holds the particle where it is for the rest of its life, so it marks the end of its trace. Kill removes it and frees its slot. Step animation switches at the key.";
enum class Particle3DAvoidBlocked : std::uint8_t { stop, kill, keep_going };
inline constexpr std::string_view kParticle3DAvoidBlocked = "particles3d.avoid_blocked";
inline constexpr std::array<std::string_view,3> kParticle3DAvoidBlockedModes{"stop", "kill", "keep_going"};
inline constexpr std::string_view kParticle3DAvoidBlockedHelp = "What a particle does when Change Direction finds no free direction within Max Tries. Stop holds it where it is for the rest of its life. Kill removes it and frees its slot. Keep Going lets it continue on its current direction, crossing the Trail or entering the object ahead. Step animation switches at the key.";
inline constexpr std::string_view kParticle3DAvoidOwn = "particles3d.avoid_own";
inline constexpr std::string_view kParticle3DAvoidOwnHelp = "Whether a particle also avoids its own Trail. On, a particle cannot cross the path it has drawn, so spirals and loops close in on themselves and end. Off, it avoids only the Trails of other particles and may cross its own. Step animation switches at the key.";
inline constexpr std::string_view kParticle3DAvoidTrails = "particles3d.avoid_trails";
inline constexpr std::string_view kParticle3DAvoidTrailsHelp = "Whether particles avoid the Trails of this particle system. On, a particle reacts before it would cross a Trail, as Thickness and Own Trail describe. Off, Trails are ignored and particles avoid only the objects in the Objects list, so a system can draw Trails that cross each other while still flowing around objects. Step animation switches at the key.";
// The objects an Avoid operator avoids: Solids and glTF models, in list order. Edits are
// `<prefix>add` (value: the object), `<prefix><object>.source` (value: its replacement) and
// `<prefix><object>.remove`.
inline constexpr std::string_view kParticle3DAvoidObjectsPrefix = "particles3d.avoid_objects.";
inline constexpr std::string_view kParticle3DAvoidObjectsHelp = "The 3D objects particles avoid: Solids (shapes with a Solid tag) and glTF models, up to 8. A particle reacts before its path ahead would come within Margin of an object's surface; running along a surface is not a detection. Add an object with the picker or by dropping it from the Object Manager. A hidden object still blocks, so an invisible obstacle can shape the flow. Moving, rotating or scaling an object is followed at every step; a model whose animation clip plays cannot be avoided yet. Not animatable; changing the list resimulates.";
inline constexpr std::size_t kParticle3DAvoidObjectLimit = 8;
// Follow Surface (7.4): particles within Capture Distance of a listed object flow over its
// surface. Its Surfaces list edits like Avoid's Objects list.
inline constexpr std::string_view kParticle3DSurfaceMovement = "particles3d.surface_movement";
inline constexpr std::string_view kParticle3DSurfaceMovementHelp = "Whether particles ride along when a surface moves, turns or scales: on, a captured particle is carried with the surface point under it and keeps its place on a moving object; off, the surface slides under the particles while still holding them at their offset. A particle that leaves a moving surface keeps the surface's motion only when this is on. Step animation switches at the key.";
inline constexpr std::string_view kParticle3DSurfaceSeparate = "particles3d.surface_separate";
inline constexpr std::string_view kParticle3DSurfaceSeparateHelp = "Whether particles can break away from the surface, like airflow separating from a car's rear edge. On, the surface holds a particle with at most Adhesion: where staying on needs more, because it takes a convex bend too fast or a force such as Gravity pushes it off, the particle keeps the rest of its speed away from the surface and leaves. Inside Capture Distance Adhesion still draws it back, so a slow particle can be caught again. Off, captured particles always follow the surface. Step animation switches at the key.";
inline constexpr std::string_view kParticle3DSurfaceObjectsPrefix = "particles3d.surface_objects.";
inline constexpr std::string_view kParticle3DSurfaceObjectsHelp = "The 3D objects particles flow over: Solids (shapes with a Solid tag) and glTF models, up to 8. A particle within Capture Distance of the nearest listed surface is turned along it and pulled to Offset; hidden objects still hold particles, so an invisible shape can guide the flow. Pick objects with the picker or drop them from the Object Manager; drop onto an entry to replace it. Changing the list resimulates.";
// Form (7.4): particles travel to destinations on the nested shapes and the listed 3D objects
// and form them, taking their colour. Operation picks where destinations lie, Distribution how
// they spread, Approach how particles travel there and On Arrival what happens when they arrive.
enum class Particle3DFormOperation : std::uint8_t {
  surface, polygon_centers, edges, vertices_random, vertices_ordered, vertices_ordered_random
};
inline constexpr std::string_view kParticle3DFormOperation = "particles3d.form_operation";
inline constexpr std::array<std::string_view,6> kParticle3DFormOperations{"surface", "polygon_centers", "edges",
    "vertices_random", "vertices_ordered", "vertices_ordered_random"};
inline constexpr std::string_view kParticle3DFormOperationHelp = "Where on the targets particles form, for the nested shapes and the listed 3D objects alike. Surface covers the filled areas of shapes and the faces of models and Solids evenly by area. Polygon Centers puts particles on the centre of each mesh triangle, or of each nested shape, each equally often. Edges places them along the outlines of shapes and the mesh edges of models (a Solid's sharp edges) evenly by length. Vertices Random puts each particle on a randomly picked mesh vertex or path anchor point. Vertices Ordered hands out the vertices in order, one per particle in birth order, and starts again once every vertex is taken, so a burst of as many particles as vertices covers each vertex once. Vertices Ordered Random does the same in an order shuffled by Seed. Step animation switches at the key; a change resimulates.";
// Form Objects (7.4): the listed Solids and glTF models are targets beside the nested shapes.
inline constexpr std::string_view kParticle3DFormObjectsPrefix = "particles3d.form_objects.";
inline constexpr std::string_view kParticle3DFormObjectsHelp = "The 3D objects particles form beside the nested shapes: Solids (shapes with a Solid tag) and glTF models, up to 8. All targets share the particles by their size in document pixels, so a Form can cover text and a model together. Destinations follow each object's movement, skin and morph animation, and take its material colour (a model's base colour texture and vertex colours, a Solid's material). Pick objects with the picker or drop them from the Object Manager; a hidden object is still formed.";
// Form Align to Normal (7.4): turns formed particles to lie on the target surface.
inline constexpr std::string_view kParticle3DFormAlign = "particles3d.form_align";
inline constexpr std::string_view kParticle3DFormAlignHelp = "Turns particles as they approach so that they lie on the target, facing out along its surface normal: Cards and Sprites flatten onto a model's faces like scales, and lie in the plane of nested shapes. The turn starts within Align Distance and is complete on arrival at 100% Align Strength. Turning the Form on makes the system carry orientation, which resimulates. Step animation switches at the key.";
enum class Particle3DFormDistribution : std::uint8_t { even, random };
inline constexpr std::string_view kParticle3DFormDistribution = "particles3d.form_distribution";
inline constexpr std::array<std::string_view,2> kParticle3DFormDistributions{"even", "random"};
inline constexpr std::string_view kParticle3DFormDistributionHelp = "How destinations spread over the shape. Even gives the particles in birth order points of an evenly spreading sequence, so any run of births covers the whole shape without clumps or gaps and the shape fills in smoothly. Random gives each particle a random point picked from its identity and Seed, which leaves clumps and gaps like scattered sand. Step animation switches at the key; a change resimulates.";
enum class Particle3DFormApproach : std::uint8_t { time, speed };
inline constexpr std::string_view kParticle3DFormApproach = "particles3d.form_approach";
inline constexpr std::array<std::string_view,2> kParticle3DFormApproaches{"time", "speed"};
inline constexpr std::string_view kParticle3DFormApproachHelp = "How particles travel to their destinations. Time: every particle arrives Time seconds after the Form takes it, whatever its speed, so a burst arrives together and a moving shape is caught on time. Particle Speed: particles keep the speed they had when the Form took them (at least Min Speed) and, with Braking, slow down inside Brake Distance. Both stop exactly on the destination, never stepping past it. Step animation switches at the key; a change resimulates.";
enum class Particle3DFormArrival : std::uint8_t { hold, release, kill };
inline constexpr std::string_view kParticle3DFormArrival = "particles3d.form_arrival";
inline constexpr std::array<std::string_view,3> kParticle3DFormArrivals{"hold", "release", "kill"};
inline constexpr std::string_view kParticle3DFormArrivalHelp = "What happens when a particle reaches its destination. Hold keeps it on the shape, moving with it, while this Form applies; nest the Form in a Condition (age, time, a Field region) or key Strength to 0 to let the formed shape go, and the particles fly on under the forces. Release lets it fly on at once with its velocity, and this Form never takes it again. Kill removes it and frees its slot. Step animation switches at the key; a change resimulates.";
inline constexpr std::string_view kParticle3DFormBraking = "particles3d.form_braking";
inline constexpr std::string_view kParticle3DFormBrakingHelp = "Particle Speed: slows particles down as they near their destinations. Inside Brake Distance the speed falls in proportion to the remaining distance, never below Min Speed, so particles settle onto the shape instead of striking it at full speed. Off, they arrive at full speed and stop on the destination. Step animation switches at the key; a change resimulates.";
inline constexpr std::size_t kParticle3DFormLimit = 24; // Form operators per system (state mask bits).
// An operator's list of 3D objects (Avoid's Objects, Follow Surface's Surfaces): Solids and glTF
// models, in list order, at most kParticle3DAvoidObjectLimit. Edits are `<prefix>add` (value: the
// object), `<prefix><object>.source` (value: its replacement) and `<prefix><object>.remove`.
struct Particle3DObjectList final {
  Particle3DRole role;
  std::string_view prefix, help;
  std::vector<Uuid> Particle3DIntent::*member;
  std::string_view json;   // Document member holding the list.
  std::string_view api;    // describe() field and particle_edit kind.
  std::string_view noun;   // The operator's name in messages.
};
[[nodiscard]] const Particle3DObjectList* particle_3d_object_list(Particle3DRole role) noexcept;
[[nodiscard]] const Particle3DObjectList* particle_3d_object_list(std::string_view property) noexcept;
// Repel and Flock (7.4): which neighbours each particle visits, and which particles count.
enum class Particle3DNeighbourMode : std::uint8_t { exact, fast };
inline constexpr std::string_view kParticle3DNeighbourMode = "particles3d.neighbour_mode";
inline constexpr std::array<std::string_view,2> kParticle3DNeighbourModes{"exact", "fast"};
inline constexpr std::string_view kParticle3DNeighbourModeHelp = "How many neighbours each particle looks at. Exact uses every particle within Radius, so dense clumps cost more. Fast looks at no more than 16 particles per grid cell, spread evenly and weighted to stand for the rest, so the cost stays constant; dense clumps then move with slight grain. Sampled at each integration step; Step animation switches at that step.";
enum class Particle3DNeighbours : std::uint8_t { scope, all };
inline constexpr std::string_view kParticle3DNeighbours = "particles3d.neighbours";
inline constexpr std::array<std::string_view,2> kParticle3DNeighbourScopes{"scope", "all"};
inline constexpr std::string_view kParticle3DNeighboursHelp = "Which particles act as neighbours. Scope: inside a Particle Group only the other members of that group, elsewhere every particle. All Particles: every particle of the system, so a group can avoid or chase the rest. Sampled at each integration step; Step animation switches at that step.";
inline constexpr std::string_view kParticle3DFollowEndHelp = "What happens to a particle that travels past the end of an open path. Release lets it fly on with its current velocity, Loop moves it back to the path's start with the same offset from the path, and Kill removes it and frees its slot. Closed paths have no end. Step animation.";
enum class Particle3DShutter : std::uint8_t { artboard, custom };
inline constexpr std::string_view kParticle3DShutter = "particles3d.shutter";
inline constexpr std::array<std::string_view,2> kParticle3DShutters{"artboard", "custom"};
inline constexpr std::string_view kParticle3DShutterHelp = "Exposure used by this system's Motion Blur. Artboard uses the artboard Shutter Angle, centred on the frame, like other motion blur. Custom uses this system's Shutter Angle and Shutter Phase. Render-only; Step animation switches at the current frame.";
inline constexpr std::string_view kParticle3DVisibility = "particles3d.visibility";
inline constexpr std::string_view kParticle3DVisibilityHelp = "Fade coverage and emitted light of every particle in this system by current camera forward depth in document pixels, without resimulation. Near and far ramps multiply. Applies to Full and Points previews; disabled preserves full visibility.";
inline constexpr std::string_view kParticle3DFog = "particles3d.fog";
inline constexpr std::string_view kParticle3DFogHelp = "Tint every particle and Trail of this system toward Fog Color by its own camera forward depth, so translucent clouds fade correctly instead of taking one depth per pixel. Coverage and draw order are unchanged; only colour changes. Changing fog never resimulates. Step animation switches at the key.";
inline constexpr std::string_view kParticle3DFogColor = "particles3d.fog_color";
inline constexpr std::string_view kParticle3DFogColorHelp = "Colour distant particles fade toward, independent of each Emitter's Intensity. Alpha scales Fog Amount. Click to open the color picker or drag to sample the screen. Animatable; samples the current frame without resimulating.";
inline constexpr std::string_view kParticle3DMotionBlur = "particles3d.motion_blur";
inline constexpr std::string_view kParticle3DMotionBlurHelp = "Stretch every particle of this system along its screen motion during the artboard Shutter Angle, centred on the frame and including camera motion, without resimulation. Energy is conserved; viewport streaks are limited to 128 output pixels. Full preview and output only; disabled keeps particles sharp.";
// Disk cache (7.7, P3D-005): play the System from its baked state instead of simulating.
inline constexpr std::string_view kParticle3DCache = "particles3d.cache";
inline constexpr std::string_view kParticle3DCacheHelp = "Play this system from its baked disk cache instead of simulating it. Bake Cache writes the cache beside the saved document, in its Bakes folder, so the canvas, renders, vecto-cli and other machines play exactly the baked particles. Emitter, force and operator edits do not reach a baked cache until you bake again; Look, Trail shaping, Depth Fog, Visibility and the camera still apply. Step animation switches at the key.";
enum class Particle3DCacheRetime : std::uint8_t { off, speed, frame };
inline constexpr std::string_view kParticle3DCacheRetime = "particles3d.cache_retime";
inline constexpr std::array<std::string_view,3> kParticle3DCacheRetimes{"off", "speed", "frame"};
inline constexpr std::string_view kParticle3DCacheRetimeHelp = "How document time picks the baked frame shown. Off plays the cache at the frames it was baked at. Speed plays it faster or slower, starting Offset frames in; animating Speed ramps smoothly. Frame shows the baked frame named by Cache Frame, so its keys can hold, reverse or scrub the simulation. Between baked frames particles move along their velocity. Step animation switches at the key.";
enum class Particle3DCacheOutside : std::uint8_t { hold, loop, hide };
inline constexpr std::string_view kParticle3DCacheOutside = "particles3d.cache_outside";
inline constexpr std::array<std::string_view,3> kParticle3DCacheOutsides{"hold", "loop", "hide"};
inline constexpr std::string_view kParticle3DCacheOutsideHelp = "What a retimed cache shows before its first or after its last baked frame. Hold keeps the nearest baked frame, Loop wraps around the baked range, Hide shows no particles. Step animation switches at the key.";
enum class Particle3DSpace : std::uint8_t { world, local };
inline constexpr std::string_view kParticle3DSpace = "particles3d.space";
inline constexpr std::string_view kParticle3DSpaceHelp = "World leaves existing particles in artboard space when the system moves. Local carries the cloud with the system and its parents, including rotation and scale. Step animation switches at integration-step boundaries while preserving world position and velocity; forces retain their world-space units.";
struct Particle3DRoleInfo final {
  Particle3DRole role;
  std::string_view id, name, action;
};
inline constexpr std::array kParticle3DRoles{
    Particle3DRoleInfo{Particle3DRole::system, "system", "3D Particle System", "CreateParticles3D"},
    Particle3DRoleInfo{Particle3DRole::emitter, "emitter", "Emitter", "CreateParticles3DEmitter"},
    Particle3DRoleInfo{Particle3DRole::group, "group", "Particle Group", "CreateParticles3DGroup"},
    Particle3DRoleInfo{Particle3DRole::collide, "collide", "Collide", "CreateParticles3DCollide"},
    Particle3DRoleInfo{Particle3DRole::speed, "speed", "Speed", "CreateParticles3DSpeed"},
    Particle3DRoleInfo{Particle3DRole::kill, "kill", "Kill", "CreateParticles3DKill"},
    Particle3DRoleInfo{Particle3DRole::spin, "spin", "Spin", "CreateParticles3DSpin"},
    Particle3DRoleInfo{Particle3DRole::align, "align", "Align", "CreateParticles3DAlign"},
    Particle3DRoleInfo{Particle3DRole::follow, "follow_path", "Follow Path", "CreateParticles3DFollowPath"},
    Particle3DRoleInfo{Particle3DRole::sprite, "sprite", "Sprite", "CreateParticles3DSprite"},
    Particle3DRoleInfo{Particle3DRole::trail, "trail", "Trail", "CreateParticles3DTrail"},
    Particle3DRoleInfo{Particle3DRole::repel, "repel", "Repel", "CreateParticles3DRepel"},
    Particle3DRoleInfo{Particle3DRole::flock, "flock", "Flock", "CreateParticles3DFlock"},
    Particle3DRoleInfo{Particle3DRole::condition, "condition", "Condition", "CreateParticles3DCondition"},
    Particle3DRoleInfo{Particle3DRole::change_group, "change_group", "Change Group", "CreateParticles3DChangeGroup"},
    Particle3DRoleInfo{Particle3DRole::grid_flow, "grid_flow", "Grid Flow", "CreateParticles3DGridFlow"},
    Particle3DRoleInfo{Particle3DRole::avoid, "avoid", "Avoid", "CreateParticles3DAvoid"},
    Particle3DRoleInfo{Particle3DRole::connect, "connect", "Connect", "CreateParticles3DConnect"},
    Particle3DRoleInfo{Particle3DRole::kaleidoscope, "kaleidoscope", "Kaleidoscope", "CreateParticles3DKaleidoscope"},
    Particle3DRoleInfo{Particle3DRole::surface_follow, "surface_follow", "Follow Surface", "CreateParticles3DFollowSurface"},
    Particle3DRoleInfo{Particle3DRole::form, "form", "Form", "CreateParticles3DForm"}};
[[nodiscard]] constexpr const Particle3DRoleInfo* particle_3d_role_info(Particle3DRole role) {
  for (const auto& value : kParticle3DRoles) if (value.role == role) return &value;
  return nullptr;
}
struct Particle3DIntent final {
  Particle3DRole role{Particle3DRole::system};
  Particle3DSpace space{Particle3DSpace::world};
  double maximum{1'000'000}, seed{1};
  // Appearance (emitters, and groups that override it).
  double size{4}, intensity{1}, opacity{1}, size_variation{}, opacity_variation{}, hue_variation{};
  // Lighting (8.6): Light Response blends the own colour with the 3D Layer's lighting;
  // Roundness shades camera-facing particles as spheres; Translucency passes light from behind.
  double light_response{}, roundness{1}, translucency{};
  // Shadows (8.6): what these particles cast into the 3D Layer's grid, and whether lit particles
  // read it; Shadow Density scales the optical depth they cast.
  bool cast_shadows{true}, receive_shadows{true};
  double shadow_density{1};
  double streak_length{.25}, streak_max_length{100};
  bool override_appearance{};
  Particle3DShape look_shape{Particle3DShape::glow};
  Particle3DBlend look_blend{Particle3DBlend::add};
  Color look_color{255,255,255,255};
  std::vector<SplineProfilePoint> look_size_life;
  std::vector<SplineProfilePoint> look_opacity_life;
  std::vector<GradientStop> look_color_life;
  // System render settings.
  bool visibility{}, motion_blur{};
  // Depth Fog (8.6): render-only, sampled for the current frame.
  bool fog{};
  Color fog_color{38,46,64,255};
  double fog_near{100}, fog_far{10000}, fog_amount{1};
  Particle3DShutter shutter{Particle3DShutter::artboard};
  double shutter_angle{180}, shutter_phase{};
  double near_vanish{}, near_fade{100}, far_fade{10000}, far_vanish{20000};
  // Disk cache playback (7.7): render-only, sampled for the current frame.
  bool cache{};
  Particle3DCacheRetime cache_retime{Particle3DCacheRetime::off};
  Particle3DCacheOutside cache_outside{Particle3DCacheOutside::hold};
  double cache_speed{1}, cache_offset{}, cache_frame{};
  double tick_rate{60}, substeps{1}, pre_roll{};
  double output_samples{}; // Render-only; zero keeps the analytic camera effects in output.
  // Render-only fade toward the 3D Layer surface behind a particle, in % of its radius
  // (particles-3d-gltf.md 4.3); zero is a hard intersection.
  double soft_intersection{100};
  // Emission.
  Particle3DEmitterShape emitter_shape{Particle3DEmitterShape::sphere};
  Particle3DEmitFrom emit_from{Particle3DEmitFrom::fill};
  Particle3DDirection direction{Particle3DDirection::outward};
  Particle3DEmission emission{Particle3DEmission::always};
  double emission_start{}, emission_end{5}, burst_count{1000}, burst_interval{}, inherit_velocity{};
  double rate{1}, lifetime{10}, radius{150}, width{300}, height{300}, depth{300}, speed{30};
  double lifetime_variation{}, speed_variation{}, spread{}, rotation_variation{};
  // Even births and branch fans along lines, outlines and particle paths (4.2).
  Particle3DDistribution distribution{Particle3DDistribution::random};
  double spacing{20}, spacing_jitter{.25}, branches{1}, branch_angle{90}, branch_angle_variation{}, branch_roll{}, branch_roll_variation{};
  // Shape Particles: inherited color (Emission sets how many children each Source spawns);
  // Image: the pixel's color.
  bool inherit_color{true};
  Particle3DImageWeight image_weight{Particle3DImageWeight::alpha};
  Particle3DObjectEmit object_emit{Particle3DObjectEmit::surface};
  Particle3DObjectFill object_fill{Particle3DObjectFill::random_exact};
  double object_spacing{20};
  // Collide operator.
  Particle3DColliderShape collide_shape{Particle3DColliderShape::plane};
  Particle3DCollideSide collide_side{Particle3DCollideSide::outside};
  Particle3DCollision collision{Particle3DCollision::bounce};
  double collide_radius{100}, collide_width{400}, collide_height{400}, collide_depth{400}, bounce{.5}, friction{.2};
  // Speed operator.
  Particle3DSpeedMode speed_mode{Particle3DSpeedMode::limit};
  double speed_minimum{}, speed_maximum{200}, speed_target{100}, speed_scale{.5};
  // Kill operator.
  Particle3DKillMode kill_mode{Particle3DKillMode::age};
  Particle3DColliderShape kill_shape{Particle3DColliderShape::plane};
  Particle3DCollideSide kill_side{Particle3DCollideSide::inside};
  double kill_rate{1}, kill_age{2}, kill_collisions{1}, kill_minimum{10}, kill_maximum{100'000}, kill_radius{100}, kill_width{400}, kill_height{400}, kill_depth{400};
  // Spin and Align operators.
  Particle3DSpinAxis spin_axis{Particle3DSpinAxis::random};
  double spin_rate{180}, spin_variation{.5};
  Particle3DAlignAxis align_axis{Particle3DAlignAxis::x};
  double align_strength{1};
  // Follow Path operator.
  Particle3DFollowEnd follow_end{Particle3DFollowEnd::release};
  double follow_speed{200}, follow_strength{.99}, follow_radius{20}, follow_range{};
  // Repel and Flock operators.
  Particle3DNeighbourMode neighbour_mode{Particle3DNeighbourMode::exact};
  Particle3DNeighbours neighbours{Particle3DNeighbours::scope};
  double repel_radius{30}, repel_strength{500};
  double flock_radius{60}, flock_separation{300}, flock_alignment{.5}, flock_cohesion{100};
  // Grid Flow operator.
  Particle3DGridChange grid_change{Particle3DGridChange::distance};
  Particle3DGridPlane grid_plane{Particle3DGridPlane::xy};
  Particle3DGridTurn grid_turn{Particle3DGridTurn::both};
  bool grid_snap{};
  double grid_distance{30}, grid_time{.5}, grid_variation{.5};
  double grid_heading{90}, grid_heading_variation{}, grid_heading_chance{.6};
  double grid_pitch{90}, grid_pitch_variation{}, grid_pitch_chance{.3};
  double grid_constrain{}, grid_cell{20}, grid_seed{1};
  // Avoid: look-ahead Detection Distance and Trail Thickness (document pixels), the response
  // to a detection, and the search for a free direction.
  Particle3DAvoidResponse avoid_response{Particle3DAvoidResponse::change_direction};
  Particle3DAvoidBlocked avoid_blocked{Particle3DAvoidBlocked::stop};
  bool avoid_own{true};
  double avoid_distance{12}, avoid_variation{}, avoid_thickness{2};
  double avoid_turn_angle{15}, avoid_tries{8}, avoid_seed{1};
  // Avoid: whether Trails count, the Solids and glTF models avoided, the Margin kept from
  // their surfaces (document pixels) and the Resolution of their distance grids.
  bool avoid_trails{true};
  std::vector<Uuid> avoid_objects;
  double avoid_margin{2}, avoid_resolution{64};
  // Follow Surface: the Solids and glTF models followed, Capture Distance and Offset (document
  // pixels), Pull and Friction (shares per second), their variations, the Resolution of the
  // distance grids and whether particles ride along with moving surfaces.
  std::vector<Uuid> surface_objects;
  double surface_distance{30}, surface_pull{.99}, surface_pull_variation{}, surface_offset{2}, surface_offset_variation{};
  double surface_friction{}, surface_resolution{64}, surface_seed{1};
  bool surface_movement{true};
  // Separate: whether the surface holds particles with at most Adhesion (document pixels per
  // second squared, with its per-particle variation) instead of always.
  bool surface_separate{false};
  double surface_adhesion{400}, surface_adhesion_variation{};
  // Form: the part of the nested shapes formed, how destinations spread, how particles travel
  // there and what happens on arrival; Time (seconds), speeds (document pixels per second),
  // distances (document pixels) and shares.
  Particle3DFormOperation form_operation{Particle3DFormOperation::surface};
  Particle3DFormDistribution form_distribution{Particle3DFormDistribution::even};
  Particle3DFormApproach form_approach{Particle3DFormApproach::time};
  Particle3DFormArrival form_arrival{Particle3DFormArrival::hold};
  bool form_braking{true};
  double form_time{2}, form_time_variation{.25}, form_min_speed{30}, form_brake_distance{100};
  double form_strength{1}, form_tolerance{1}, form_offset{}, form_offset_variation{}, form_color{1}, form_seed{1};
  // Form targets beside the nested shapes, and Align to Normal with its distance (document
  // pixels) and strength (share).
  std::vector<Uuid> form_objects;
  bool form_align{false};
  double form_align_distance{100}, form_align_strength{1};
  // Condition: one test, combined with the enclosing Conditions.
  Particle3DConditionProperty condition_property{Particle3DConditionProperty::life};
  Particle3DExtract condition_extract{Particle3DExtract::y};
  Particle3DComparison condition_comparison{Particle3DComparison::greater};
  Particle3DCombine condition_combine{Particle3DCombine::and_};
  bool condition_bypass{};
  double condition_value{.5}, condition_value_2{1}, condition_tolerance{.01}, condition_chance{1}, condition_seed{1};
  // Change Group: the target Particle Group (nil: none). Emitter in Shape Particles: the
  // Source group, system or emitter (nil: every other emitter of the system), and the
  // Condition its Source particles must pass to spawn (nil: always).
  Uuid target, condition;
  // Emitter in Image or Object mode: the image, paint layer or glTF model it births on (nil: none).
  Uuid source;
  // Sprite artwork.
  Particle3DSpriteTiming sprite_timing{Particle3DSpriteTiming::loop};
  // Appearance owner: which of its Sprite objects each particle shows.
  Particle3DSpritePick sprite_pick{Particle3DSpritePick::iterate};
  double sprite_seed{1};
  // Trail object: history Length (seconds) and Points, then render-only shaping along it.
  double trail_length{.5}, trail_points{32}, trail_width{4}, trail_opacity{1}, trail_intensity{1};
  Particle3DBlend trail_blend{Particle3DBlend::add};
  Particle3DTrailColor trail_color{Particle3DTrailColor::particle};
  std::vector<SplineProfilePoint> trail_width_profile;
  std::vector<SplineProfilePoint> trail_opacity_profile;
  std::vector<GradientStop> trail_gradient;
  // Connect object: Connection Distance and Min Distance (document pixels), Maximum
  // Connections, then render-only line appearance and Distance Fade.
  double connect_distance{60}, connect_min_distance{}, connect_maximum{3};
  double connect_width{1}, connect_opacity{1}, connect_intensity{1}, connect_fade_start{30};
  Particle3DBlend connect_blend{Particle3DBlend::add};
  Particle3DConnectColor connect_color_mode{Particle3DConnectColor::particle};
  Color connect_color{255,255,255,255};
  bool connect_fade{true};
  // Kaleidoscope object: per-axis mirrors, then radial copies around its Z axis.
  std::array<Particle3DKaleidoscopeMirror,3> kaleidoscope_mirror{};
  Particle3DKaleidoscopeRadial kaleidoscope_radial{Particle3DKaleidoscopeRadial::wedge};
  Particle3DKaleidoscopeAxis kaleidoscope_axis{Particle3DKaleidoscopeAxis::z};
  double kaleidoscope_sectors{6};
  bool kaleidoscope_alternate{true};
  friend bool operator==(const Particle3DIntent&, const Particle3DIntent&) = default;
};
// Which objects own a numeric property: System simulation, System render, Emitter
// emission, appearance (Emitters and Groups), the Collide, Speed, Kill, Spin, Align or Follow
// Path operator, a Sprite or a Trail.
enum class Particle3DScope : std::uint8_t { system, render, emitter, appearance, collide, speed, kill, spin, align, follow, sprite, trail, neighbour, repel, flock, condition, grid_flow, avoid, connect, kaleidoscope, surface_follow, form };
struct Particle3DNumber final {
  std::string_view id, label, tooltip;
  double Particle3DIntent::*member;
  double minimum, maximum;
  Particle3DScope scope;
  bool integral{};
};
inline constexpr std::array kParticle3DNumbers{
    Particle3DNumber{"particles3d.maximum", "Maximum Particles", "Maximum live particles. Births beyond this limit are dropped in identity order; existing particles keep their identity.", &Particle3DIntent::maximum, 1, 10'000'000, Particle3DScope::system, true},
    Particle3DNumber{"particles3d.tick_rate", "Tick Rate", "Simulation ticks per second, independent of document FPS. Sampled at each integration step start; each step lasts 1 / (Tick Rate × Substeps) seconds. Higher rates improve integration accuracy and increase simulation work.", &Particle3DIntent::tick_rate, 1, 240, Particle3DScope::system},
    Particle3DNumber{"particles3d.substeps", "Substeps", "Integration steps per simulation tick. Sampled at each step start with Step animation. Higher values improve force integration and increase simulation work without changing emission per second.", &Particle3DIntent::substeps, 1, 16, Particle3DScope::system, true},
    Particle3DNumber{"particles3d.pre_roll", "Pre-roll (s)", "Seconds simulated before the artboard timeline start. Sampled at the requested frame; changing or animating this value replays from the new start. Emitters, forces and transforms sample their actual earlier timeline times, so particles can already be aged and moving at the start frame.", &Particle3DIntent::pre_roll, 0, 600, Particle3DScope::system},
    Particle3DNumber{"particles3d.output_samples", "Output Samples", "Lens and shutter samples in final output renders. 0 keeps the faster viewport approximations of Depth of Field and Motion Blur. Above 0, output averages this many renders, each from one share of the camera aperture and one slice of the shutter: crisp disc bokeh, correct overlap of defocused and moving particles. Render cost grows with the count; the viewport and simulation are unchanged.", &Particle3DIntent::output_samples, 0, 256, Particle3DScope::system, true},
    Particle3DNumber{"particles3d.soft_intersection", "Soft Intersection (%)", "How softly particles meet the 3D Layer surfaces they pass in front of, as a percentage of each particle's radius. A particle fades out linearly as its centre approaches the surface behind it, so particles born on or crossing a model do not show a hard cut. 0 keeps a hard intersection. Applies inside a 3D Layer in the viewport; render-only, without resimulation.", &Particle3DIntent::soft_intersection, 0, 1000, Particle3DScope::system},
    Particle3DNumber{"particles3d.shutter_angle", "Shutter Angle", "Custom exposure in degrees of one frame: 180 opens the shutter for half a frame, 360 for a whole frame, up to 720 for two. Longer exposures give longer motion streaks. Used when Shutter is Custom; render-only, without resimulation.", &Particle3DIntent::shutter_angle, 0, 720, Particle3DScope::render},
    Particle3DNumber{"particles3d.shutter_phase", "Shutter Phase", "Offset of the custom exposure centre in degrees of one frame: 0 centres it on the frame, negative values trail behind the particle, positive values lead it. Used when Shutter is Custom; render-only, without resimulation.", &Particle3DIntent::shutter_phase, -360, 360, Particle3DScope::render},
    Particle3DNumber{"particles3d.fog_near", "Fog Near (px)", "Camera forward depth in document pixels where Depth Fog starts. Particles at this depth or nearer keep their own colour. Independent of Fog Far; if Fog Far is not beyond it, particles switch to full fog at Fog Far. Animatable; samples the current frame without resimulating.", &Particle3DIntent::fog_near, 0, 1'000'000, Particle3DScope::render},
    Particle3DNumber{"particles3d.fog_far", "Fog Far (px)", "Camera forward depth in document pixels where Depth Fog reaches Fog Amount. Between Fog Near and Fog Far the fog grows linearly with depth. Animatable; samples the current frame without resimulating.", &Particle3DIntent::fog_far, 0, 1'000'000, Particle3DScope::render},
    Particle3DNumber{"particles3d.fog_amount", "Fog Amount", "Strength of Depth Fog at Fog Far and beyond. 100% replaces the particle's colour with Fog Color, keeping its coverage; lower values leave some of its own colour. Animatable; samples the current frame without resimulating.", &Particle3DIntent::fog_amount, 0, 1, Particle3DScope::render},
    Particle3DNumber{"particles3d.near_vanish", "Near Vanish (px)", "Camera forward depth in document pixels at or below which particles vanish when Visibility is enabled. Near fade increases linearly to full visibility at Near Fade. Equal or reversed near thresholds make a hard boundary here; no companion value is changed.", &Particle3DIntent::near_vanish, 0, 1'000'000, Particle3DScope::render},
    Particle3DNumber{"particles3d.near_fade", "Near Fade (px)", "Camera forward depth in document pixels where the near fade reaches full visibility. Requires Visibility. When this is at or below Near Vanish, the near fade becomes a hard boundary at Near Vanish. Samples the current frame without resimulation.", &Particle3DIntent::near_fade, 0, 1'000'000, Particle3DScope::render},
    Particle3DNumber{"particles3d.far_fade", "Far Fade (px)", "Camera forward depth in document pixels where the far fade starts decreasing from full visibility. Requires Visibility. When this is at or above Far Vanish, the far fade becomes a hard boundary at Far Vanish. Samples the current frame without resimulation.", &Particle3DIntent::far_fade, 0, 1'000'000, Particle3DScope::render},
    Particle3DNumber{"particles3d.far_vanish", "Far Vanish (px)", "Camera forward depth in document pixels at or beyond which particles vanish when Visibility is enabled. Far fade decreases linearly from Far Fade. Equal or reversed far thresholds make a hard boundary here; no companion value is changed.", &Particle3DIntent::far_vanish, 0, 1'000'000, Particle3DScope::render},
    Particle3DNumber{"particles3d.cache_speed", "Speed", "Retime Speed: how fast the baked cache plays. 100% plays it at the baked rate, 50% half as fast, 0% holds the current frame. The frame shown is Offset plus Speed summed over the frames since the timeline start, so animating Speed ramps playback smoothly. Particles between baked frames move along their velocity.", &Particle3DIntent::cache_speed, 0, 10, Particle3DScope::render},
    Particle3DNumber{"particles3d.cache_offset", "Offset", "Retime Speed: baked frames skipped at the timeline start; negative values start the cache later. Animatable.", &Particle3DIntent::cache_offset, -1'000'000, 1'000'000, Particle3DScope::render},
    Particle3DNumber{"particles3d.cache_frame", "Cache Frame", "Retime Frame: the baked frame shown, in the document frame numbers it was baked at. Fractions move particles along their velocity between baked frames. Key it to hold, slow down, reverse or scrub the simulation.", &Particle3DIntent::cache_frame, -1'000'000, 1'000'000, Particle3DScope::render},
    Particle3DNumber{"particles3d.radius", "Radius", "Disc or Sphere radius in local document units. Sampled at birth. Use the shared Transform scale to stretch the emission shape.", &Particle3DIntent::radius, 0, 1'000'000, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.width", "Width", "Line length, or Rectangle and Box size along local X, in local document units. Sampled at birth.", &Particle3DIntent::width, 0, 1'000'000, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.height", "Height", "Rectangle and Box size along local Y in local document units. Sampled at birth.", &Particle3DIntent::height, 0, 1'000'000, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.depth", "Depth", "Box size along local Z in local document units. Sampled at birth.", &Particle3DIntent::depth, 0, 1'000'000, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.rate", "Birth Rate", "Particles emitted per second. Births are distributed within each simulation tick. With Shape Particles: per second for each Source particle that passes the Condition.", &Particle3DIntent::rate, 0, 10'000'000, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.burst_count", "Burst Count", "Particles born at once in each burst when Emission is Burst; with Shape Particles, by each Source particle when it starts to pass the Condition. Births beyond Maximum Particles are dropped. Sampled at the integration step containing each burst.", &Particle3DIntent::burst_count, 0, 10'000'000, Particle3DScope::emitter, true},
    Particle3DNumber{"particles3d.burst_interval", "Burst Interval", "Seconds between repeated bursts. 0 bursts once at Emission Start; above 0 bursts again every interval up to and including Emission End. With Shape Particles: again every interval of the Source particle's age while it passes the Condition. Intervals shorter than 1 ms burst every 1 ms. Sampled at each integration step start.", &Particle3DIntent::burst_interval, 0, 600, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.emission_start", "Emission Start", "Document time in seconds (frame divided by frame rate) when Start to End emission begins, or when a Burst births. Negative times fall in Pre-roll. Births before the simulation starts never happen.", &Particle3DIntent::emission_start, -1'000'000, 1'000'000, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.emission_end", "Emission End", "Document time in seconds when Start to End emission stops, and the last time a repeating Burst can fire. Particles already born live out their Lifespan. Equal or earlier than Emission Start emits nothing in Start to End; a Burst still fires once at Emission Start.", &Particle3DIntent::emission_end, -1'000'000, 1'000'000, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.inherit_velocity", "Inherit Velocity", "Fraction of the emitter's own motion at the birth point added to each particle's initial velocity: 100% moves with the emitter, 0% ignores its motion. Includes animated position, rotation and scale of the emitter and its parents; in Local Simulation Space only motion relative to the system counts. With Shape Particles it is the share of the parent particle's velocity instead. Sampled at birth.", &Particle3DIntent::inherit_velocity, 0, 10, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.object_spacing", "Grid Spacing", "Distance between the lattice points of an Object emitter with Volume Fill Grid, in document pixels as the source is placed (scaling the source scales its lattice). Smaller spacing gives more points: the lattice may hold at most 4,194,304 points across the source's bounds. The lattice is aligned to the source's own origin. Sampled at each simulation step; an animated spacing rebuilds the lattice for each step it changes.", &Particle3DIntent::object_spacing, .5, 100'000, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.lifetime_variation", "Lifespan Variation", "Random change of each particle's Lifespan, as a fraction of it: 50% gives lifespans from half to one and a half times Lifespan. Sampled at birth from the particle's identity, so replays are identical.", &Particle3DIntent::lifetime_variation, 0, 1, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.speed_variation", "Speed Variation", "Random change of each particle's Initial Speed, as a fraction of it: 50% gives speeds from half to one and a half times Initial Speed. Sampled at birth from the particle's identity.", &Particle3DIntent::speed_variation, 0, 1, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.spread", "Spread", "Cone half-angle in degrees around the Direction: 0 keeps the exact direction, 90 a hemisphere, 180 every direction. Sampled at birth.", &Particle3DIntent::spread, 0, 180, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.spacing", "Spacing", "With Distribution Even: the distance between births along a Line or an outline, in the emitter's own units (scaling the emitter scales it), or with Shape Particles the distance each Source particle travels between spawns, in document pixels. A Line or outline holds at most 65,536 points; a shorter Spacing than that allows is widened. Sampled at each simulation step.", &Particle3DIntent::spacing, .5, 100'000, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.spacing_jitter", "Jitter", "With Distribution Even: how far each birth may move from its even point, as a share of Spacing. 0% keeps a perfectly regular row; 100% allows births to touch. Two births are never closer than Spacing x (1 - Jitter). Each point keeps its own offset, so replays are identical. Sampled at each simulation step.", &Particle3DIntent::spacing_jitter, 0, 1, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.branches", "Branches", "How many particles each birth makes on a Line, an outline (Emit From Stroke), Object Edges or with Shape Particles. 1 births single particles as Direction sets. 2 births a mirrored pair that leaves the line at Branch Angle to both sides, like the veins of a leaf or the barbs of a feather; 3 or more spread evenly around the line. All branches of one birth share its place, time, speed, lifespan and variations, so they stay exact mirror images. Birth Rate and Burst Count count births, so each makes this many particles. Sampled at birth.", &Particle3DIntent::branches, 1, 8, Particle3DScope::emitter, true},
    Particle3DNumber{"particles3d.branch_angle", "Branch Angle", "With 2 or more Branches: the angle between each branch and the line it leaves, in degrees. 0 runs along the line's direction (an outline's drawing direction, a Line's +X or a Source particle's travel), 90 leaves straight out to the side, 180 runs back. Below 90 the branches lean forward like a feather's barbs. Replaces Direction; Spread still widens each branch. Sampled at birth.", &Particle3DIntent::branch_angle, 0, 180, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.branch_angle_variation", "Angle Variation", "With 2 or more Branches: random change of Branch Angle for each birth, up to this many degrees either way. All branches of a birth share it, so pairs stay mirrored. Sampled at birth.", &Particle3DIntent::branch_angle_variation, 0, 90, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.branch_roll", "Roll", "With 2 or more Branches: turns the branches around the line they leave, in degrees. 0 keeps a pair in the emitter's plane (the plane of the outline or Line; with Shape Particles the plane across the emitter's +Z axis), so flat designs stay flat; 90 turns the pair to stand out of that plane. Sampled at birth.", &Particle3DIntent::branch_roll, -180, 180, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.branch_roll_variation", "Roll Variation", "With 2 or more Branches: random change of Roll for each birth, up to this many degrees either way, so pairs turn around the line at different angles. All branches of a birth share it. Sampled at birth.", &Particle3DIntent::branch_roll_variation, 0, 180, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.rotation_variation", "Rotation Variation", "Random turn of each particle's starting orientation: 0 starts every particle flat in the artboard plane, facing the front, and 100% gives uniformly random orientations. Sampled at birth from the particle's identity. Only Card particles show their orientation.", &Particle3DIntent::rotation_variation, 0, 1, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.lifetime", "Lifespan", "Lifetime in seconds, sampled at birth. Changing it does not change the lifespan of existing particles.", &Particle3DIntent::lifetime, .01, 600, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.speed", "Initial Speed", "Initial speed in document units per second along the Direction, sampled at birth in the emitter's local frame.", &Particle3DIntent::speed, -1'000'000, 1'000'000, Particle3DScope::emitter},
    Particle3DNumber{"particles3d.seed", "Seed", "Deterministic random seed for this emitter's births. Animated seed changes affect births from that tick onward.", &Particle3DIntent::seed, 0, 2147483647, Particle3DScope::emitter, true},
    Particle3DNumber{"particles3d.look_size", "Size", "Footprint diameter in artboard pixels before viewport zoom. Glow uses this as its six-sigma diameter; Point includes a one-pixel Gaussian filter and conserves energy below one pixel. Sampled at the current frame without resimulation.", &Particle3DIntent::size, 0, 256, Particle3DScope::appearance},
    Particle3DNumber{"particles3d.size_variation", "Size Variation", "Random change of each particle's Size, as a fraction of it: 50% gives sizes from half to one and a half times Size. Fixed per particle identity, so it never flickers; applies at the current frame without resimulation.", &Particle3DIntent::size_variation, 0, 1, Particle3DScope::appearance},
    Particle3DNumber{"particles3d.opacity_variation", "Opacity Variation", "Random reduction of each particle's Opacity, as a fraction of it: 50% gives opacities from half to full Opacity. Fixed per particle identity, so it never flickers; applies at the current frame without resimulation.", &Particle3DIntent::opacity_variation, 0, 1, Particle3DScope::appearance},
    Particle3DNumber{"particles3d.hue_variation", "Hue Variation", "Random hue shift of each particle's color, keeping its perceived lightness: 100% shifts hues up to half the color wheel either way. White and gray particles stay neutral; Color over Life is shifted too. Fixed per particle identity; applies at the current frame without resimulation.", &Particle3DIntent::hue_variation, 0, 1, Particle3DScope::appearance},
    Particle3DNumber{"particles3d.sprite_seed", "Seed", "Picks which nested Sprite or 3D object each particle shows when Pick is Random; another seed gives a different mix of the same objects. Fixed per particle identity; render-only, without resimulation; Step animation switches at the key.", &Particle3DIntent::sprite_seed, 0, 2'147'483'647, Particle3DScope::appearance, true},
    Particle3DNumber{"particles3d.streak_length", "Streak Length", "How far back along its path a Streak reaches, in seconds of travel at the particle's current velocity: a particle moving at 400 px/s with 0.25 s draws a 100 px streak behind it. Faster particles draw longer streaks; particles at rest draw a round dot. Size sets the streak's width. Applies to the Streak Type; samples the current frame without resimulation.", &Particle3DIntent::streak_length, 0, 10, Particle3DScope::appearance},
    Particle3DNumber{"particles3d.streak_max_length", "Max Length", "Longest Streak on screen, in artboard pixels before viewport zoom. A faster particle keeps its head where it is and shortens its tail. Lower values bound the rendering work of very fast particles. Applies to the Streak Type; samples the current frame without resimulation.", &Particle3DIntent::streak_max_length, 0, 1000, Particle3DScope::appearance},
    Particle3DNumber{"particles3d.look_intensity", "HDR Intensity", "Linear emitted-light multiplier. Values above 1 retain HDR energy for Glow and Bloom FX. Changes affect every living particle it applies to without resimulation.", &Particle3DIntent::intensity, 0, 1000, Particle3DScope::appearance},
    Particle3DNumber{"particles3d.look_opacity", "Opacity", "Coverage and emitted-light multiplier, from transparent (0) to full profile coverage (1). Multiplies Color alpha. Add blending emits without absorbing particles behind it.", &Particle3DIntent::opacity, 0, 1, Particle3DScope::appearance},
    Particle3DNumber{"particles3d.light_response", "Light Response", "Blends each particle's own color (0%) with its color lit by the 3D Layer's Area Lights and environment (100%), so particles shade like matte spheres. At 0% no lighting is gathered or computed; outside a 3D Layer there is no light and particles keep their color. An approximation: lit particles do not light or reflect in other objects; Cast Shadows and Receive Shadows add shadows within the 3D Layer. Animatable; samples the current frame without resimulating.", &Particle3DIntent::light_response, 0, 1, Particle3DScope::appearance},
    Particle3DNumber{"particles3d.roundness", "Roundness", "How round lit particles look: 100% shades each camera-facing particle as a sphere, bright on the side toward a light; 0% lights it as a flat disc facing the camera, evenly across. Cards and Oriented Sprites are lit by their own plane. Needs Light Response above 0%. Animatable; samples the current frame without resimulating.", &Particle3DIntent::roundness, 0, 1, Particle3DScope::appearance},
    Particle3DNumber{"particles3d.translucency", "Translucency", "Light from behind that passes through lit particles, as in smoke or dust against a light: 0% lights only the side facing a light; 100% lets light behind a particle brighten it as much as light in front. Needs Light Response above 0%. Animatable; samples the current frame without resimulating.", &Particle3DIntent::translucency, 0, 1, Particle3DScope::appearance},
    Particle3DNumber{"particles3d.shadow_density", "Shadow Density", "How dark these particles' shadows are: scales the light they block in the 3D Layer's shadow grid, so faint smoke can still cast a visible shadow (100% blocks as much as the particles cover; 400% four times as much, up to fully dark). Needs Cast Shadows. Animatable; samples the current frame without resimulating.", &Particle3DIntent::shadow_density, 0, 4, Particle3DScope::appearance},
    Particle3DNumber{"particles3d.collide_radius", "Radius", "Sphere radius, or the radius of the Capsule and its round ends, in the Collide object's local document units. Use the shared Transform scale to stretch the collider. Sampled at each integration step.", &Particle3DIntent::collide_radius, 0, 1'000'000, Particle3DScope::collide},
    Particle3DNumber{"particles3d.collide_width", "Width", "Box size along the Collide object's local X in local document units. Sampled at each integration step.", &Particle3DIntent::collide_width, 0, 1'000'000, Particle3DScope::collide},
    Particle3DNumber{"particles3d.collide_height", "Height", "Box size along local Y, or the Capsule's full length along local Y including its round ends, in local document units. Sampled at each integration step.", &Particle3DIntent::collide_height, 0, 1'000'000, Particle3DScope::collide},
    Particle3DNumber{"particles3d.collide_depth", "Depth", "Box size along the Collide object's local Z in local document units. Sampled at each integration step.", &Particle3DIntent::collide_depth, 0, 1'000'000, Particle3DScope::collide},
    Particle3DNumber{"particles3d.bounce", "Bounce", "Share of the approach speed a particle keeps when it bounces off the collider: 0% stops it at the surface, 100% bounces it back at full speed. Slow contacts, such as particles resting on a floor, never bounce, so they settle instead of jittering. Used when Response is Bounce; sampled at each integration step.", &Particle3DIntent::bounce, 0, 1, Particle3DScope::collide},
    Particle3DNumber{"particles3d.friction", "Friction", "Sliding resistance when a particle bounces: the speed along the surface drops by Friction times the speed change across it, so particles resting on a surface stop sliding while glancing hits keep most of their speed. 0% slides freely. Used when Response is Bounce; sampled at each integration step.", &Particle3DIntent::friction, 0, 1, Particle3DScope::collide},
    Particle3DNumber{"particles3d.speed_minimum", "Minimum", "Lowest speed in document pixels per second when Mode is Limit: slower moving particles speed up along their direction. Particles at rest stay at rest. When Minimum exceeds Maximum, Maximum wins. Sampled at each integration step.", &Particle3DIntent::speed_minimum, 0, 1'000'000, Particle3DScope::speed},
    Particle3DNumber{"particles3d.speed_maximum", "Maximum", "Highest speed in document pixels per second when Mode is Limit: faster particles slow down along their direction, however strong the forces. Sampled at each integration step.", &Particle3DIntent::speed_maximum, 0, 1'000'000, Particle3DScope::speed},
    Particle3DNumber{"particles3d.speed_target", "Speed", "Speed in document pixels per second that every moving particle keeps when Mode is Set; forces then only turn it. Sampled at each integration step.", &Particle3DIntent::speed_target, 0, 1'000'000, Particle3DScope::speed},
    Particle3DNumber{"particles3d.speed_scale", "Scale", "Speed multiplier over each second when Mode is Scale, applied smoothly at every step: 100% keeps the speed, 50% halves it every second, 200% doubles it. Independent of Tick Rate and Substeps. Sampled at each integration step.", &Particle3DIntent::speed_scale, 0, 10, Particle3DScope::speed},
    Particle3DNumber{"particles3d.kill_rate", "Rate", "Deaths per second where the Fields value is 100% when Mode is Field; a value of 50% dies half as fast and 0% never. Each particle draws its own chance at every integration step, so the result does not depend on Tick Rate and repeats when scrubbing. Sampled at each integration step.", &Particle3DIntent::kill_rate, 0, 1000, Particle3DScope::kill},
    Particle3DNumber{"particles3d.kill_age", "Age", "Particle age in seconds since birth at which Mode Age removes particles, whatever their Lifespan; shorter Lifespans still end particles first. Sampled at each integration step, so animating it changes which living particles are removed.", &Particle3DIntent::kill_age, 0, 100'000, Particle3DScope::kill},
    Particle3DNumber{"particles3d.kill_collisions", "Collisions", "Number of hits on Collide operators at which Mode Collisions removes a particle. A particle that hits a Bounce collider three times is removed on the third hit with 3. Counts stop at 127, so higher values remove nothing. Animatable; sampled at each integration step.", &Particle3DIntent::kill_collisions, 1, 127, Particle3DScope::kill, true},
    Particle3DNumber{"particles3d.kill_minimum", "Minimum", "Speed in document pixels per second below which Mode Speed removes particles, for example to clear particles that came to rest. 0 removes no slow particles. Sampled at each integration step.", &Particle3DIntent::kill_minimum, 0, 1'000'000, Particle3DScope::kill},
    Particle3DNumber{"particles3d.kill_maximum", "Maximum", "Speed in document pixels per second above which Mode Speed removes particles. Sampled at each integration step.", &Particle3DIntent::kill_maximum, 0, 1'000'000, Particle3DScope::kill},
    Particle3DNumber{"particles3d.kill_radius", "Radius", "Sphere radius, or the radius of the Capsule and its round ends, of the Region in the Kill object's local document units. Use the shared Transform scale to stretch it. Sampled at each integration step.", &Particle3DIntent::kill_radius, 0, 1'000'000, Particle3DScope::kill},
    Particle3DNumber{"particles3d.kill_width", "Width", "Region Box size along the Kill object's local X in local document units. Sampled at each integration step.", &Particle3DIntent::kill_width, 0, 1'000'000, Particle3DScope::kill},
    Particle3DNumber{"particles3d.kill_height", "Height", "Region Box size along local Y, or the Capsule's full length along local Y including its round ends, in local document units. Sampled at each integration step.", &Particle3DIntent::kill_height, 0, 1'000'000, Particle3DScope::kill},
    Particle3DNumber{"particles3d.kill_depth", "Depth", "Region Box size along the Kill object's local Z in local document units. Sampled at each integration step.", &Particle3DIntent::kill_depth, 0, 1'000'000, Particle3DScope::kill},
    Particle3DNumber{"particles3d.spin_rate", "Rate", "Turn in degrees per second about the Axis; negative values turn the other way. Sampled at each integration step, so animating it speeds up or slows the spin of living particles. Only Card particles show their orientation.", &Particle3DIntent::spin_rate, -36'000, 36'000, Particle3DScope::spin},
    Particle3DNumber{"particles3d.spin_variation", "Rate Variation", "Random change of each particle's Rate, as a fraction of it: 50% gives rates from half to one and a half times Rate. Sampled from the particle's identity, so it never flickers.", &Particle3DIntent::spin_variation, 0, 1, Particle3DScope::spin},
    Particle3DNumber{"particles3d.align_strength", "Strength", "Share of the remaining turn towards the direction of travel made over each second, applied smoothly at every step so the result does not depend on Tick Rate: 100% aligns at once, 0 leaves orientation alone. Sampled at each integration step.", &Particle3DIntent::align_strength, 0, 1, Particle3DScope::align},
    Particle3DNumber{"particles3d.follow_speed", "Speed", "Speed in document pixels per second that particles travel along the path, in the direction the path is drawn; negative values travel backwards. 0 holds particles still on the path. Sampled at each integration step.", &Particle3DIntent::follow_speed, -100'000, 100'000, Particle3DScope::follow},
    Particle3DNumber{"particles3d.follow_strength", "Strength", "How firmly particles are steered onto the path: the share of the difference between a particle's velocity and its path velocity removed over each second, applied smoothly at every step so the result does not depend on Tick Rate. 100% follows exactly, lower values drift wider in bends. Sampled at each integration step.", &Particle3DIntent::follow_strength, 0, 1, Particle3DScope::follow},
    Particle3DNumber{"particles3d.follow_radius", "Tube Radius", "Thickness of the stream in document pixels: particles within this distance of the path keep their offset from it, particles farther out are drawn back to the tube without overshooting. 0 pulls every particle onto the path. Sampled at each integration step.", &Particle3DIntent::follow_radius, 0, 1'000'000, Particle3DScope::follow},
    Particle3DNumber{"particles3d.follow_range", "Range", "Largest distance in document pixels from the path at which particles are affected; particles farther away move freely. 0 affects every particle of the system. Sampled at each integration step.", &Particle3DIntent::follow_range, 0, 1'000'000, Particle3DScope::follow},
    Particle3DNumber{"particles3d.repel_radius", "Radius", "Distance in document pixels over which particles push each other apart, or pull together when Strength is negative. The push fades smoothly to zero at Radius. Larger radii find more neighbours and cost more. Sampled at each integration step.", &Particle3DIntent::repel_radius, 0, 100'000, Particle3DScope::repel},
    Particle3DNumber{"particles3d.repel_strength", "Strength", "Acceleration in document pixels per second squared between two touching particles, fading to zero at Radius. Pushes from several neighbours add up to at most Strength, so dense clumps spread without exploding. Negative values attract particles into clumps and strands. Sampled at each integration step.", &Particle3DIntent::repel_strength, -10'000'000, 10'000'000, Particle3DScope::repel},
    Particle3DNumber{"particles3d.flock_radius", "Radius", "How far each particle sees its flock mates, in document pixels. Separation, Alignment and Cohesion act only on mates within this distance. Larger radii find more neighbours and cost more. Sampled at each integration step.", &Particle3DIntent::flock_radius, 0, 100'000, Particle3DScope::flock},
    Particle3DNumber{"particles3d.flock_separation", "Separation", "Acceleration in document pixels per second squared that pushes two touching flock mates apart, fading to zero at Radius. Pushes from several mates add up to at most Separation. Keeps the flock from collapsing. Sampled at each integration step.", &Particle3DIntent::flock_separation, 0, 10'000'000, Particle3DScope::flock},
    Particle3DNumber{"particles3d.flock_alignment", "Alignment", "How strongly each particle matches the average velocity of its mates within Radius: the share of the difference removed over each second, applied smoothly at every step. 0 ignores the mates' heading; 100% matches it at once. Sampled at each integration step.", &Particle3DIntent::flock_alignment, 0, 1, Particle3DScope::flock},
    Particle3DNumber{"particles3d.flock_cohesion", "Cohesion", "Acceleration in document pixels per second squared towards the centre of the mates within Radius, at full strength when that centre is Radius away. Keeps the flock together. Sampled at each integration step.", &Particle3DIntent::flock_cohesion, 0, 10'000'000, Particle3DScope::flock},
    Particle3DNumber{"particles3d.trail_length", "Length", "Seconds of each particle's recent path the trail reaches back from the particle. Recorded during simulation: changing or animating it resimulates. After a particle dies its trail stays at the place it died and shrinks away over this time.", &Particle3DIntent::trail_length, 0, 60, Particle3DScope::trail},
    Particle3DNumber{"particles3d.trail_points", "Points", "Positions recorded along Length, from 2 to 128; more points follow curved paths more smoothly and cost more memory and drawing work. Recorded during simulation: changing or animating it resimulates. Step animation.", &Particle3DIntent::trail_points, 2, kParticle3DTrailMaximumPoints, Particle3DScope::trail, true},
    Particle3DNumber{"particles3d.trail_width", "Width", "Width of the trail in artboard pixels at the particle, before viewport zoom, like particle Size, multiplied along the trail by Width along Trail. Render-only, without resimulation; animating it changes the current frame.", &Particle3DIntent::trail_width, 0, 1000, Particle3DScope::trail},
    Particle3DNumber{"particles3d.trail_opacity", "Opacity", "Coverage and emitted-light multiplier of the trail, multiplied along the trail by Opacity along Trail and the gradient's alpha. Render-only, without resimulation.", &Particle3DIntent::trail_opacity, 0, 1, Particle3DScope::trail},
    Particle3DNumber{"particles3d.trail_intensity", "Intensity", "Brightness multiplier of the trail's emitted light; values above 1 make glowing trails for bloom and other light effects. Render-only, without resimulation.", &Particle3DIntent::trail_intensity, 0, 100, Particle3DScope::trail},
    Particle3DNumber{"particles3d.grid_distance", "Distance", "Distance in document pixels a particle travels along one direction before it may turn, when Change is Distance. The distance left carries over from step to step, so the spacing of turns does not depend on Tick Rate, Substeps or particle speed. With Snap to Grid, segments run the nearest whole number of cells. Sampled when a segment starts.", &Particle3DIntent::grid_distance, 1, 100'000, Particle3DScope::grid_flow},
    Particle3DNumber{"particles3d.grid_time", "Time", "Seconds a particle travels along one direction before it may turn, when Change is Time. Faster particles draw longer segments. The time left carries over from step to step, independent of Tick Rate and Substeps. Sampled when a segment starts.", &Particle3DIntent::grid_time, 0.01, 600, Particle3DScope::grid_flow},
    Particle3DNumber{"particles3d.grid_variation", "Variation", "How much each segment's Distance or Time varies: at 50% segments run between half and one and a half times the value. Every segment of every particle draws its own length from the particle's identity and Seed, so the result repeats exactly. Sampled when a segment starts.", &Particle3DIntent::grid_variation, 0, 1, Particle3DScope::grid_flow},
    Particle3DNumber{"particles3d.grid_heading", "Heading Angle", "Angle in degrees a particle turns within its plane at the end of a segment (around the object's Z axis when Plane is Any). 90 gives right-angle traces, 60 hexagonal and 45 octagonal ones, small angles gentle zigzags and 180 sends particles straight back. Sampled at each integration step.", &Particle3DIntent::grid_heading, 0, 180, Particle3DScope::grid_flow},
    Particle3DNumber{"particles3d.grid_heading_variation", "Heading Variation", "Random amount in degrees added to or subtracted from Heading Angle at every turn, drawn from the particle's identity and Seed. 0 keeps every turn at exactly Heading Angle. Sampled at each integration step.", &Particle3DIntent::grid_heading_variation, 0, 180, Particle3DScope::grid_flow},
    Particle3DNumber{"particles3d.grid_heading_chance", "Heading Chance", "Chance that a particle makes its Heading turn at the end of a segment; otherwise it continues straight for another segment. 0% never turns, 100% turns at every segment end. Sampled at each integration step.", &Particle3DIntent::grid_heading_chance, 0, 1, Particle3DScope::grid_flow},
    Particle3DNumber{"particles3d.grid_pitch", "Pitch Angle", "Angle in degrees a particle tilts towards or away from the object's Z axis at the end of a segment, when Plane is Any. 90 sends traces straight up or down the third dimension; 60 with a Heading Angle of 60 builds hexagonal traces in space. Sampled at each integration step.", &Particle3DIntent::grid_pitch, 0, 180, Particle3DScope::grid_flow},
    Particle3DNumber{"particles3d.grid_pitch_variation", "Pitch Variation", "Random amount in degrees added to or subtracted from Pitch Angle at every turn, drawn from the particle's identity and Seed, when Plane is Any. Sampled at each integration step.", &Particle3DIntent::grid_pitch_variation, 0, 180, Particle3DScope::grid_flow},
    Particle3DNumber{"particles3d.grid_pitch_chance", "Pitch Chance", "Chance that a particle makes its Pitch turn at the end of a segment, when Plane is Any; it can make a Heading turn at the same time. 0% keeps particles from tilting. Sampled at each integration step.", &Particle3DIntent::grid_pitch_chance, 0, 1, Particle3DScope::grid_flow},
    Particle3DNumber{"particles3d.grid_constrain", "Constrain", "Pulls every direction towards the object's angle steps: the directions a whole number of Heading Angle steps from this Grid Flow object's X axis and, when Plane is Any, a whole number of Pitch Angle steps from its plane. 0% keeps the direction each particle arrives with and turns relative to it, so traces fan out at every angle. 100% puts every segment on those shared directions whatever the emitter: a strict square grid at 90 degrees, a hexagonal one at 60. Values between tighten the traces towards them. Sampled at each integration step.", &Particle3DIntent::grid_constrain, 0, 1, Particle3DScope::grid_flow},
    Particle3DNumber{"particles3d.grid_cell", "Cell Size", "Spacing of the lattice in document pixels, measured in this Grid Flow object's frame, when Snap to Grid is on. Turn points lie on lattice lines this far apart, and each segment runs a whole number of cells. Sampled when a segment starts.", &Particle3DIntent::grid_cell, 1, 100'000, Particle3DScope::grid_flow},
    Particle3DNumber{"particles3d.grid_seed", "Seed", "Picks each particle's segment lengths and turns; another seed draws different traces with the same settings. The same seed always repeats the same traces. Step animation switches at the key.", &Particle3DIntent::grid_seed, 0, 2'147'483'647, Particle3DScope::grid_flow, true},
    Particle3DNumber{"particles3d.avoid_distance", "Detection Distance", "How far ahead along its direction, in document pixels, a particle notices a Trail or a listed object. A longer distance makes particles react earlier and keep a wider gap; a shorter one lets them come closer before they react. A particle that approaches a Trail squarely ends up about this far from it, and from an object this far beyond its Margin. The look-ahead is never shorter than the distance the particle moves in one step, so fast particles cannot jump across a Trail or into an object. Animatable; sampled at each integration step.", &Particle3DIntent::avoid_distance, 0, 100'000, Particle3DScope::avoid},
    Particle3DNumber{"particles3d.avoid_variation", "Variation", "How much Detection Distance differs from particle to particle: at 50% each particle looks ahead between half and one and a half times the distance, fixed per particle from its identity and Seed, so particles do not all react at the same moment. Animatable; sampled at each integration step.", &Particle3DIntent::avoid_variation, 0, 1, Particle3DScope::avoid},
    Particle3DNumber{"particles3d.avoid_thickness", "Thickness", "How thick, in document pixels, Trails count as when particles look for them, measured from the Trail's centre line to each side. A particle reacts when its path ahead closes in on a Trail to within this distance, whatever width the Trail is drawn with. Trails it is leaving or running alongside do not count, so Trails that begin at the same point can part and particles can travel side by side. Animatable; sampled at each integration step.", &Particle3DIntent::avoid_thickness, 0.01, 10'000, Particle3DScope::avoid},
    Particle3DNumber{"particles3d.avoid_margin", "Margin", "Distance in document pixels that particles keep from the surface of every object in the Objects list. A particle reacts when its path ahead would come within this distance of a surface, so 0 lets particles just clear an object and larger values leave a wider gap all around it. An object that is not a closed solid, such as a single plane or a model with holes, always keeps a gap of about one cell of its distance grid (see Resolution). Animatable; sampled at each integration step.", &Particle3DIntent::avoid_margin, 0, 100'000, Particle3DScope::avoid},
    Particle3DNumber{"particles3d.avoid_resolution", "Resolution", "How finely each object in the Objects list is measured: the number of distance grid cells along the object's longest side. Edges, corners and thin parts are rounded to about one cell, and a wall thinner than a cell can let particles through, so raise it for small details or thin objects. Each doubling takes eight times the memory and a longer preparation whenever the object's shape changes; a grid never holds more than about 8 million points, so a cube-shaped object tops out near 200. Step animation switches at the key.", &Particle3DIntent::avoid_resolution, 16, 256, Particle3DScope::avoid, true},
    Particle3DNumber{"particles3d.avoid_turn_angle", "Turn Angle", "Step in degrees by which a particle without Grid Flow turns when On Detection is Change Direction: it tries one step to either side of its direction, then two, and so on, in the plane of its direction and the detected Trail or the object's surface, and takes the first free direction. Small angles give gentle swerves, large ones sharp turns. Grid Flow particles use their Grid Flow angles instead. Animatable; sampled at each integration step.", &Particle3DIntent::avoid_turn_angle, 1, 180, Particle3DScope::avoid},
    Particle3DNumber{"particles3d.avoid_tries", "Max Tries", "How many directions a particle tests when On Detection is Change Direction before it gives up and does what If No Direction Is Free says. Raise it when particles stop although a free direction is visible; lower it to simulate faster. Step animation switches at the key.", &Particle3DIntent::avoid_tries, 1, 64, Particle3DScope::avoid, true},
    Particle3DNumber{"particles3d.avoid_seed", "Seed", "Picks each particle's Detection Distance within Variation and the order in which it tries directions; another seed draws different traces with the same settings. The same seed always repeats the same traces. Step animation switches at the key.", &Particle3DIntent::avoid_seed, 0, 2'147'483'647, Particle3DScope::avoid, true},
    Particle3DNumber{"particles3d.surface_distance", "Capture Distance", "How close, in document pixels from its centre, a particle must come to the nearest listed surface before it follows it. Inside this distance it is turned along the surface and pulled to Offset; a particle carried farther away by forces, bends or an open edge flies on with its velocity. Animatable; sampled at each integration step start.", &Particle3DIntent::surface_distance, 0, 100'000, Particle3DScope::surface_follow},
    Particle3DNumber{"particles3d.surface_pull", "Pull", "How firmly captured particles are drawn to Offset from the surface: the share of the remaining gap closed over each second, independent of Tick Rate. 100% snaps a particle onto the surface in one step; low values let it settle softly. Animatable; sampled at each integration step start.", &Particle3DIntent::surface_pull, 0, 1, Particle3DScope::surface_follow},
    Particle3DNumber{"particles3d.surface_pull_variation", "Pull Variation", "How much Pull differs from particle to particle: each particle's Pull lies up to this much above or below it, fixed per particle from its identity and Seed. Animatable; sampled at each integration step start.", &Particle3DIntent::surface_pull_variation, 0, 1, Particle3DScope::surface_follow},
    Particle3DNumber{"particles3d.surface_offset", "Offset", "Height in document pixels above the surface at which captured particles travel, measured from the particle's centre (particle Size plays no part, so a size edit never resimulates). On an open surface particles stay at least about half a distance-grid cell away. Animatable; sampled at each integration step start.", &Particle3DIntent::surface_offset, 0, 100'000, Particle3DScope::surface_follow},
    Particle3DNumber{"particles3d.surface_offset_variation", "Offset Variation", "How much Offset differs from particle to particle, in document pixels: each particle travels up to this much higher or lower, fixed per particle from its identity and Seed, so a stream over a surface gets depth. Animatable; sampled at each integration step start.", &Particle3DIntent::surface_offset_variation, 0, 100'000, Particle3DScope::surface_follow},
    Particle3DNumber{"particles3d.surface_friction", "Friction", "How quickly captured particles slow down along the surface: the share of their speed lost over each second. 0% keeps their speed; 100% stops them at once, so they stick where they land. Animatable; sampled at each integration step start.", &Particle3DIntent::surface_friction, 0, 1, Particle3DScope::surface_follow},
    Particle3DNumber{"particles3d.surface_adhesion", "Adhesion", "How strongly the surface holds particles when Separate is on, in document pixels per second squared: the largest acceleration it can apply to keep a particle on. Following a bend takes speed squared divided by its radius, so fast particles break away at sharp convex edges while slow ones and gentle curves stay attached; a force pushing a particle off, such as Gravity under an overhang, breaks it away when it is stronger than Adhesion. Inside Capture Distance a particle that has left is drawn back with this acceleration, so a high Capture Distance can catch it again. Animatable; sampled at each integration step start.", &Particle3DIntent::surface_adhesion, 0, 1'000'000, Particle3DScope::surface_follow},
    Particle3DNumber{"particles3d.surface_adhesion_variation", "Adhesion Variation", "How much Adhesion differs from particle to particle, in document pixels per second squared: each particle's Adhesion lies up to this much above or below it, fixed per particle from its identity and Seed, so neighbouring particles break away at slightly different places. Animatable; sampled at each integration step start.", &Particle3DIntent::surface_adhesion_variation, 0, 1'000'000, Particle3DScope::surface_follow},
    Particle3DNumber{"particles3d.surface_resolution", "Resolution", "How finely each listed surface is measured: the number of distance grid cells along the longest side of its bounds, from 16 to 256. Higher values follow small details and sharp edges more closely but take longer to prepare and more memory. Step animation switches at the key; a change resimulates.", &Particle3DIntent::surface_resolution, 16, 256, Particle3DScope::surface_follow, true},
    Particle3DNumber{"particles3d.surface_seed", "Seed", "Picks each particle's Pull, Offset and Adhesion within their variations; another seed gives every particle another draw. Step animation switches at the key.", &Particle3DIntent::surface_seed, 0, 2'147'483'647, Particle3DScope::surface_follow, true},
    Particle3DNumber{"particles3d.form_time", "Time", "Time: seconds from the moment the Form takes a particle until it reaches its destination, whatever its speed. Shorter times rush particles onto the shape; a particle the Form takes again later gets a new Time from then. Animatable; sampled at each integration step start.", &Particle3DIntent::form_time, 0, 3600, Particle3DScope::form},
    Particle3DNumber{"particles3d.form_time_variation", "Time Variation", "Time: how much each particle's Time differs, as a share of Time above or below it, fixed per particle from its identity and Seed. 0% lands a burst all at once; higher values let the shape build up over a while. Animatable; sampled at each integration step start.", &Particle3DIntent::form_time_variation, 0, 1, Particle3DScope::form},
    Particle3DNumber{"particles3d.form_min_speed", "Min Speed", "Particle Speed: the slowest speed, in document pixels per second, at which particles travel to their destinations. Particles slower than this when the Form takes them speed up to it, and Braking never slows them below it, so every particle arrives. Animatable; sampled at each integration step start.", &Particle3DIntent::form_min_speed, 0, 100'000, Particle3DScope::form},
    Particle3DNumber{"particles3d.form_brake_distance", "Brake Distance", "Particle Speed with Braking: distance in document pixels from the destination at which particles start to slow down. Their speed falls in proportion to the remaining distance, never below Min Speed. Animatable; sampled at each integration step start.", &Particle3DIntent::form_brake_distance, 0, 100'000, Particle3DScope::form},
    Particle3DNumber{"particles3d.form_strength", "Strength", "How firmly particles are steered to their destinations: the share of the difference between a particle's velocity and its steering velocity removed over each second, independent of Tick Rate. 100% steers exactly and holds arrived particles; lower values let forces and other operators bend the way there. Keying it to 0 releases held particles. Animatable; sampled at each integration step start.", &Particle3DIntent::form_strength, 0, 1, Particle3DScope::form},
    Particle3DNumber{"particles3d.form_tolerance", "Tolerance", "How close, in document pixels, a particle must pass to its destination to arrive. The whole step's path is tested, so fast particles cannot slip past. Larger values make particles arrive (and Hold, Release or Kill) a little early. Animatable; sampled at each integration step start.", &Particle3DIntent::form_tolerance, 0, 100'000, Particle3DScope::form},
    Particle3DNumber{"particles3d.form_offset", "Offset", "Moves the destinations off the targets, in document pixels: along a 3D object's surface normal at each destination (positive values outwards), and along the nested shapes' plane normal (positive values towards the camera for an unrotated Form). Animatable; sampled at each integration step start.", &Particle3DIntent::form_offset, -100'000, 100'000, Particle3DScope::form},
    Particle3DNumber{"particles3d.form_offset_variation", "Offset Variation", "How far, in document pixels, each particle's destination lies in front of or behind Offset, fixed per particle from its identity and Seed, so formed text and artwork gain depth. Animatable; sampled at each integration step start.", &Particle3DIntent::form_offset_variation, 0, 100'000, Particle3DScope::form},
    Particle3DNumber{"particles3d.form_color", "Color Amount", "How much of the target's colour particles take in place of their own Color: a nested shape's fill colour (Operation Edges: its stroke colour) at each destination, gradients included, a model's material base colour with its texture and vertex colours, or a Solid's material colour. It blends in over the way there in proportion to the distance covered, is complete on arrival and stays after a particle leaves, so a released shape keeps its colours. Color over Life, Hue Variation and Opacity still apply. Animatable; a change resimulates.", &Particle3DIntent::form_color, 0, 1, Particle3DScope::form},
    Particle3DNumber{"particles3d.form_seed", "Seed", "Picks Random destinations and each particle's Time and Offset within their variations; another seed gives every particle another draw. Step animation switches at the key.", &Particle3DIntent::form_seed, 0, 2'147'483'647, Particle3DScope::form, true},
    Particle3DNumber{"particles3d.form_align_distance", "Align Distance", "Align to Normal: distance in document pixels from the destination at which particles start to turn onto the target. They turn in step with the remaining distance, so at 100% Align Strength they lie on the surface the moment they arrive. Animatable; sampled at each integration step start.", &Particle3DIntent::form_align_distance, 0, 100'000, Particle3DScope::form},
    Particle3DNumber{"particles3d.form_align_strength", "Align Strength", "Align to Normal: how far particles turn onto the target. 100% completes the turn on arrival; lower values turn them part of the way while they approach and finish the turn more slowly while they are held, removing this share of the remaining turn each second. 0% leaves their orientation alone. Animatable; sampled at each integration step start.", &Particle3DIntent::form_align_strength, 0, 1, Particle3DScope::form},
    Particle3DNumber{"particles3d.connect_distance", "Connection Distance", "Longest line in document pixels: two particles further apart than this are never connected. Measured between the particles as drawn at the current frame. Larger distances search more neighbours per particle. Changing it never resimulates; animatable.", &Particle3DIntent::connect_distance, 0, 10000, Particle3DScope::connect},
    Particle3DNumber{"particles3d.connect_min_distance", "Min Distance", "Shortest line in document pixels: particles closer than this are not connected, so clumps do not fill with tiny lines. 0 connects particles at any distance up to Connection Distance. Changing it never resimulates; animatable.", &Particle3DIntent::connect_min_distance, 0, 10000, Particle3DScope::connect},
    Particle3DNumber{"particles3d.connect_maximum", "Maximum Connections", "Most lines one particle can have. Each particle picks its nearest neighbours within Connection Distance, ties broken by particle identity, and a line draws only when both particles picked each other, so no particle ever exceeds this number and each pair draws once. Step animation switches at the key.", &Particle3DIntent::connect_maximum, 1, kParticle3DConnectMaximum, Particle3DScope::connect, true},
    Particle3DNumber{"particles3d.connect_width", "Width", "Width of each line in document pixels, before viewport zoom, like Trail Width. Changing it never resimulates; animatable.", &Particle3DIntent::connect_width, 0, 1000, Particle3DScope::connect},
    Particle3DNumber{"particles3d.connect_opacity", "Opacity", "Overall opacity of the lines. Each line also takes the opacity of the particles at its two ends, so lines fade out with dying particles instead of popping. Changing it never resimulates; animatable.", &Particle3DIntent::connect_opacity, 0, 1, Particle3DScope::connect},
    Particle3DNumber{"particles3d.connect_intensity", "Intensity", "HDR brightness of the lines, like particle and Trail Intensity: above 1 the lines glow brighter than their colour. Changing it never resimulates; animatable.", &Particle3DIntent::connect_intensity, 0, 100, Particle3DScope::connect},
    Particle3DNumber{"particles3d.connect_fade_start", "Fade Start", "Line length in document pixels where Distance Fade begins. Shorter lines draw at full opacity; longer ones fade to nothing at Connection Distance. Changing it never resimulates; animatable.", &Particle3DIntent::connect_fade_start, 0, 10000, Particle3DScope::connect},
    Particle3DNumber{"particles3d.kaleidoscope_sectors", "Sectors", "Number of radial copies around the Kaleidoscope's Axis, from 2 to 16, each turned by a full turn divided by Sectors. With Wedge each copy repeats the slice of that angle. Every copy multiplies the drawing work of its particles. Step animation switches at the key.", &Particle3DIntent::kaleidoscope_sectors, 2, kParticle3DKaleidoscopeSectors, Particle3DScope::kaleidoscope, true},
    Particle3DNumber{"particles3d.condition_value", "Value", "Value the tested property is compared with, in the unit of the chosen Property: seconds for Age, a share of the lifespan for Life (0 to 100%; a particle reaches 100% at its death, where it takes its last test), document pixels per second for Speed and Velocity, document pixels for Position, hits for Collisions. Animatable; sampled at each integration-step start, so changing it resimulates.", &Particle3DIntent::condition_value, -1'000'000, 1'000'000, Particle3DScope::condition},
    Particle3DNumber{"particles3d.condition_value_2", "Value 2", "Between and Outside: the other end of the range, in the same unit as Value; the ends may be in either order. Animatable; sampled at each integration-step start.", &Particle3DIntent::condition_value_2, -1'000'000, 1'000'000, Particle3DScope::condition},
    Particle3DNumber{"particles3d.condition_tolerance", "Tolerance", "Equal and Not Equal: values at most this far from Value count as equal, in the same unit as Value. Animatable; sampled at each integration-step start.", &Particle3DIntent::condition_tolerance, 0, 1'000'000, Particle3DScope::condition},
    Particle3DNumber{"particles3d.condition_chance", "Chance", "Share of the particles that can pass this test, picked once per particle from its identity and Seed, so the same particles stay picked for their whole life. 100% applies the test to every particle. Animatable; sampled at each integration-step start.", &Particle3DIntent::condition_chance, 0, 1, Particle3DScope::condition},
    Particle3DNumber{"particles3d.condition_seed", "Seed", "Picks which particles Chance selects; another seed selects a different share of the same size. Step animation switches at the key.", &Particle3DIntent::condition_seed, 0, 2'147'483'647, Particle3DScope::condition, true}};
[[nodiscard]] constexpr bool particle_3d_property_applies(Particle3DScope scope, Particle3DRole role) {
  switch (scope) {
    case Particle3DScope::system: case Particle3DScope::render: return role == Particle3DRole::system;
    case Particle3DScope::emitter: return particle_3d_emitter(role);
    case Particle3DScope::appearance: return particle_3d_has_appearance(role);
    case Particle3DScope::collide: return role == Particle3DRole::collide;
    case Particle3DScope::speed: return role == Particle3DRole::speed;
    case Particle3DScope::kill: return role == Particle3DRole::kill;
    case Particle3DScope::spin: return role == Particle3DRole::spin;
    case Particle3DScope::align: return role == Particle3DRole::align;
    case Particle3DScope::follow: return role == Particle3DRole::follow;
    case Particle3DScope::sprite: return role == Particle3DRole::sprite;
    case Particle3DScope::trail: return role == Particle3DRole::trail;
    case Particle3DScope::neighbour: return role == Particle3DRole::repel || role == Particle3DRole::flock;
    case Particle3DScope::repel: return role == Particle3DRole::repel;
    case Particle3DScope::flock: return role == Particle3DRole::flock;
    case Particle3DScope::condition: return role == Particle3DRole::condition;
    case Particle3DScope::grid_flow: return role == Particle3DRole::grid_flow;
    case Particle3DScope::avoid: return role == Particle3DRole::avoid;
    case Particle3DScope::connect: return role == Particle3DRole::connect;
    case Particle3DScope::kaleidoscope: return role == Particle3DRole::kaleidoscope;
    case Particle3DScope::surface_follow: return role == Particle3DRole::surface_follow;
    case Particle3DScope::form: return role == Particle3DRole::form;
  }
  return false;
}
[[nodiscard]] constexpr bool particle_3d_property_applies(const Particle3DNumber& field, Particle3DRole role) {
  return particle_3d_property_applies(field.scope, role);
}
[[nodiscard]] bool valid_particles_3d(const Particle3DIntent&) noexcept;
// Default appearance authoring data (identity life curves, white gradient) for a new
// Emitter or Group.
void initialize_particle_3d_appearance(Particle3DIntent&);
// A Trail's default Width and Opacity along Trail: from 1 at the particle to 0 at the tail.
[[nodiscard]] inline std::vector<SplineProfilePoint> default_particle_trail_profile() {
  return {{make_uuid_v7(),0.0,1.0,{},{1.0/3.0,-1.0/3.0}},{make_uuid_v7(),1.0,0.0,{-1.0/3.0,1.0/3.0},{}}};
}
// Default Trail shaping: both profiles fading to the tail, white gradient.
void initialize_particle_3d_trail(Particle3DIntent&);
} // namespace vecto::core
