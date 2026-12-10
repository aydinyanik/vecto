#include "vecto/core/automation_tracking_solve.hpp"
#include "automation_command_scope.hpp"
#include "automation_tracking_support.hpp"
#include "vecto/core/camera_cleanup.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_masks.hpp"
#include "vecto/core/tracking_progress.hpp"
#include "vecto/core/track_ref.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_set>

// API-045 (docs/slices/API-045-tracking-solve.md): the Tracker tab's camera solve settings, known lens, analysis masks,
// surface (planar) tracks and their pins, scene alignment and placement, and solve repair through the desktop's
// TrackingCommands over explicit IDs. Every value is validated before the first native step; one native command per edit
// (its own undo step and label); the caller's object and transient track selection are restored.
namespace vecto::core {
namespace {
using namespace tracking_support;
using Kind = TrackingSolveEditKind;
using Values = std::map<std::string, PropertyValue, std::less<>>;
constexpr std::size_t kValueLimit = 16, kMaskIndices = 32;

// The value names each kind takes (the rest refuse `unknown_property`).
std::vector<std::string_view> names_of(Kind kind) {
  switch (kind) {
    case Kind::solve_settings: return {"mode", "features", "estimate_distortion", "auto_masks"};
    case Kind::lens: return {"known", "model", "focal", "center_x", "center_y", "k1", "k2", "k3", "p1", "p2", "aspect",
                             "skew", "measured_width", "measured_height"};
    case Kind::add_masks: case Kind::mask_mode: return {"mode"};
    case Kind::move_mask: return {"offset"};
    case Kind::surface_settings: return {"model"};
    case Kind::surface_region: return {"exclusion"};
    case Kind::pin_surface: return {"mode"};
    case Kind::known_distance: case Kind::scene_distance: return {"distance"};
    case Kind::place_in_scene: return {"placement"};
    case Kind::clean_up: return {"bad_frames", "bad_frame_px", "worst", "worst_percent", "short_lived", "short_frames",
                                 "high_error", "high_error_px", "delete_automatic", "corrected"};
    case Kind::disable_observations: return {"pts", "extent"};
    case Kind::dense_cloud_settings: return {"density", "min_angle"};
    default: return {};
  }
}
// How many tracks a kind names: exact counts, 0 none, -1 one or more.
int track_count(Kind kind) {
  switch (kind) {
    case Kind::key_surfaces: case Kind::surface_settings: case Kind::surface_region: case Kind::disable_observations:
    case Kind::make_manual: return -1;
    case Kind::pin_surface: case Kind::stabilize_perspective: case Kind::scene_origin: return 1;
    case Kind::scene_directions: case Kind::known_distance: return 2;
    case Kind::scene_ground: return 3;
    case Kind::place_in_scene: return -2;  // a landmark placement names one
    default: return 0;
  }
}
bool surface_kind(Kind kind) {
  return kind == Kind::key_surfaces || kind == Kind::surface_settings || kind == Kind::surface_region ||
         kind == Kind::pin_surface || kind == Kind::stabilize_perspective;
}
bool locked(const Document& document, const Uuid& id) {
  return document.effective_lock(id, LockScope::full_branch) || document.effective_lock(id, LockScope::transform);
}
bool finite(Point p) { return std::isfinite(p.x) && std::isfinite(p.y); }
}  // namespace

TrackingEditReceipt AutomationCommands::edit_tracking_solve(const AutomationState& expected,
                                                            const TrackingSolveEditRequest& request) {
  auto& session = editor_.session_;
  auto& tracking = editor_.tracking;
  TrackingEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto kind = request.kind;
  const auto& document = session.document;
  auto& refused = receipt.refused;
  if (request.tracks.size() > kTrackingTracks || request.targets.size() > kTrackingTracks ||
      request.values.size() > kValueLimit || request.indices.size() > kMaskIndices ||
      request.corners.size() > kTrackingTracks)
    return finish(refuse("limit_exceeded", "Name at most 64 tracks, targets or corner quads, 32 masks and 16 values"));
  for (const auto* polygon : {&request.region, &request.exclusion})
    if (*polygon && (*polygon)->size() > kTrackingSurfaceVertices)
      return finish(refuse("limit_exceeded", "A region or exclusion has at most 256 vertices"));

  const auto id = node(document, request.tracker);
  const auto* tracker = id ? tracker_of(document, *id, false) : nullptr;
  if (!tracker) {
    refused.push_back({request.tracker, {}, id ? "not_tracker" : "not_found"});
    return finish(refuse("refused_targets", "Name a Motion Tracker; nothing changed"));
  }
  const auto owner = tracker->owner;
  if (!tracking.available()) return finish(refuse("unavailable", tracking.unavailable_reason()));
  if (tracking.progress().running || tracking.camera_running() || tracking.armed_footage())
    return finish(refuse("busy", "Tracking analysis or a tracking pick mode is active; stop it first"));
  if (document.effective_lock(owner, LockScope::full_branch)) refused.push_back({request.tracker, {}, "locked"});

  // Tracks: counts per kind, surface kinds name surfaces.
  const auto tracks = tracks_of(*tracker, request.tracks, refused);
  const int wanted = track_count(kind);
  const bool landmark_placement = kind == Kind::place_in_scene;
  if ((wanted > 0 && request.tracks.size() != std::size_t(wanted)) || (wanted == -1 && request.tracks.empty()) ||
      (wanted == 0 && !request.tracks.empty()) || (landmark_placement && request.tracks.size() > 1))
    return finish(refuse("invalid_request", wanted > 0 ? "Name exactly " + std::to_string(wanted) + " tracks"
                                                       : wanted == 0 ? "This edit names no tracks" : "Name 1 to 64 tracks"));
  if (surface_kind(kind))
    for (const auto& track : tracks)
      if (!tracker->points.find(track)->is_surface()) refused.push_back({std::string(track.text()), {}, "wrong_kind"});
  if (kind == Kind::key_surfaces || kind == Kind::surface_settings || kind == Kind::surface_region ||
      kind == Kind::make_manual)
    for (const auto& track : tracks)
      if (tracker->points.find(track)->locked) refused.push_back({std::string(track.text()), {}, "locked"});

  // Targets: shapes (masks, Reference Shape) or artwork (pins, placement); none for the other kinds.
  std::vector<Uuid> targets;
  const auto index = node_index(document);
  for (const auto& name : request.targets) {
    const auto found = index.find(name);
    if (found == index.end()) refused.push_back({name, {}, "not_found"});
    else if (std::ranges::find(targets, found->second) != targets.end()) refused.push_back({name, {}, "duplicate"});
    else if (kind != Kind::add_masks && kind != Kind::set_mask_shape && kind != Kind::surface_region &&
             locked(document, found->second)) refused.push_back({name, {}, "locked"});
    else targets.push_back(found->second);
  }
  const bool takes_targets = kind == Kind::add_masks || kind == Kind::set_mask_shape || kind == Kind::surface_region ||
                             kind == Kind::pin_surface || kind == Kind::snap_surface || kind == Kind::place_in_scene ||
                             kind == Kind::scene_layer;
  if (!takes_targets && !request.targets.empty()) return finish(refuse("invalid_request", "This edit names no targets"));
  if ((kind == Kind::pin_surface || kind == Kind::snap_surface || kind == Kind::surface_region) && request.targets.empty())
    return finish(refuse("invalid_request", "Name the target objects"));
  if ((kind == Kind::set_mask_shape || kind == Kind::surface_region) && request.targets.size() > 1)
    return finish(refuse("invalid_request", "Name one shape"));
  if (kind == Kind::scene_layer && request.targets.size() > 1)
    return finish(refuse("invalid_request", "Name one 3D Layer, or none for the artboard's"));

  // Mask indices.
  std::vector<std::size_t> indices;
  const bool takes_indices = kind == Kind::set_mask_shape || kind == Kind::mask_mode || kind == Kind::move_mask ||
                             kind == Kind::remove_masks || kind == Kind::holdout;
  if (takes_indices != !request.indices.empty() ||
      ((kind == Kind::set_mask_shape || kind == Kind::move_mask || kind == Kind::holdout) && request.indices.size() != 1))
    return finish(refuse("invalid_request", takes_indices ? "Name the analysis mask indices" : "This edit names no masks"));
  for (const auto i : request.indices) {
    if (i < 0 || std::size_t(i) >= tracker->masks.size()) refused.push_back({std::to_string(i), {}, "not_found"});
    else if (std::ranges::find(indices, std::size_t(i)) != indices.end()) refused.push_back({std::to_string(i), {}, "duplicate"});
    else indices.push_back(std::size_t(i));
  }

  // Values: names per kind, then their types.
  Values values;
  const auto allowed = names_of(kind);
  for (const auto& [name, value] : request.values) {
    if (std::ranges::find(allowed, name) == allowed.end()) refused.push_back({{}, name, "unknown_property"});
    else if (!values.emplace(name, value).second) refused.push_back({{}, name, "duplicate"});
  }
  const auto bad = [&](std::string_view name) { refused.push_back({{}, std::string(name), "invalid_value"}); };
  const auto number = [&](std::string_view name) -> std::optional<double> {
    const auto found = values.find(name);
    if (found == values.end()) return std::nullopt;
    const auto* v = std::get_if<double>(&found->second);
    if (!v || !std::isfinite(*v)) { bad(name); return std::nullopt; }
    return *v;
  };
  const auto integer = [&](std::string_view name) -> std::optional<double> {
    const auto v = number(name);
    if (v && std::floor(*v) != *v) { bad(name); return std::nullopt; }
    return v;
  };
  const auto flag = [&](std::string_view name) -> std::optional<bool> {
    const auto found = values.find(name);
    if (found == values.end()) return std::nullopt;
    const auto* v = std::get_if<bool>(&found->second);
    if (!v) { bad(name); return std::nullopt; }
    return *v;
  };
  const auto token = [&](std::string_view name) -> std::optional<std::string> {
    const auto found = values.find(name);
    if (found == values.end()) return std::nullopt;
    const auto* v = std::get_if<std::string>(&found->second);
    if (!v) { bad(name); return std::nullopt; }
    return *v;
  };
  const auto enum_of = [&]<typename E>(std::string_view name, auto parse, E fallback) {
    const auto text = token(name);
    if (!text) return fallback;
    const auto parsed = parse(std::string_view(*text));
    if (!parsed) { bad(name); return fallback; }
    return static_cast<E>(*parsed);
  };

  // Per-kind inputs, validated in full before the first native step.
  CameraSolveSettings settings = tracker->solve_settings;
  TrackingAutoMasks auto_masks = tracker->auto_masks;
  DenseCloudSettings dense = tracker->dense;
  TrackingLens lens = tracker->lens;
  std::optional<std::pair<double, double>> measured;
  TrackingMaskMode mask_mode{TrackingMaskMode::exclude};
  int offset{};
  std::optional<SurfaceMotionModel> model;
  bool exclusion{};
  std::string pin_mode{"corner_pin"};
  double distance{};
  TrackingCommands::ScenePlacement placement{TrackingCommands::ScenePlacement::origin};
  CameraCleanupSettings cleanup;
  std::int64_t pts{};
  TrackingCommands::DisableExtent extent{TrackingCommands::DisableExtent::observation};
  switch (kind) {
    case Kind::solve_settings:
      if (request.values.empty()) return finish(refuse("invalid_request", "Name at least one setting"));
      settings.mode = enum_of("mode", camera_solve_mode_of_name, settings.mode);
      if (const auto v = integer("features")) {
        if (*v < kCameraSolveFeaturesMin || *v > kCameraSolveFeaturesMax) bad("features");
        else settings.features = int(*v);
      }
      if (const auto v = flag("estimate_distortion")) settings.estimate_distortion = *v;
      auto_masks = enum_of("auto_masks", tracking_auto_masks_of_name, auto_masks);
      break;
    case Kind::lens: {
      if (request.values.empty()) return finish(refuse("invalid_request", "Name at least one lens value"));
      const auto width = number("measured_width"), height = number("measured_height");
      if (bool(width) != bool(height)) return finish(refuse("invalid_request", "measured_width and measured_height go together"));
      if (width) {
        if (*width < 1 || *height < 1) { bad("measured_width"); break; }
        measured.emplace(*width, *height);
        lens = default_tracking_lens(*width, *height);
      }
      const auto known = flag("known");
      // A new calibration starts centred with the long side's focal length, as the Tracker tab's Known Calibration.
      if (!measured && known.value_or(true) && tracker->lens == TrackingLens{})
        lens = default_tracking_lens(double(tracker->source.width), double(tracker->source.height));
      lens.known = measured ? true : known.value_or(true);
      lens.model = enum_of("model", [](std::string_view t) { return lens_model_of_id(t); }, lens.model);
      const std::array<std::pair<const char*, double*>, 10> fields{{{"focal", &lens.focal}, {"center_x", &lens.center.x},
          {"center_y", &lens.center.y}, {"k1", &lens.k1}, {"k2", &lens.k2}, {"k3", &lens.k3}, {"p1", &lens.p1},
          {"p2", &lens.p2}, {"aspect", &lens.aspect}, {"skew", &lens.skew}}};
      for (const auto& [name, field] : fields)
        if (const auto v = number(name)) *field = *v;
      break;
    }
    case Kind::add_masks: case Kind::mask_mode:
      mask_mode = enum_of("mode", tracking_mask_mode_of_name, mask_mode);
      if (kind == Kind::mask_mode && request.values.empty()) return finish(refuse("invalid_request", "Name the mode"));
      break;
    case Kind::move_mask:
      if (const auto v = integer("offset"); v && std::abs(*v) <= double(kTrackingMaskLimit)) offset = int(*v);
      else if (!v && !values.contains("offset")) return finish(refuse("invalid_request", "Name the offset"));
      else if (v) bad("offset");
      break;
    case Kind::add_surface:
      if (request.corners.size() != 1 || !std::ranges::all_of(request.corners.front(), finite))
        return finish(refuse("invalid_request", "Name one quad of four finite source-pixel corners (TL, TR, BR, BL)"));
      break;
    case Kind::key_surfaces:
      if (request.corners.size() != request.tracks.size())
        return finish(refuse("invalid_request", "Name one corner quad per surface"));
      for (const auto& quad : request.corners)
        if (!std::ranges::all_of(quad, finite)) return finish(refuse("invalid_request", "Corners are finite source pixels"));
      break;
    case Kind::surface_settings:
      if (values.contains("model")) model = enum_of("model", surface_model_of_name, SurfaceMotionModel::perspective);
      if (request.values.empty() && !request.region && !request.exclusion)
        return finish(refuse("invalid_request", "Name a model, region or exclusion"));
      for (const auto* polygon : {&request.region, &request.exclusion})
        if (*polygon && !std::ranges::all_of(**polygon, finite))
          return finish(refuse("invalid_request", "Region and exclusion vertices are finite surface UV"));
      break;
    case Kind::surface_region:
      exclusion = flag("exclusion").value_or(false);
      break;
    case Kind::pin_surface:
      pin_mode = token("mode").value_or("corner_pin");
      if (pin_mode != "corner_pin" && pin_mode != "envelope" && pin_mode != "follow") bad("mode");
      break;
    case Kind::known_distance: case Kind::scene_distance:
      if (const auto v = number("distance"); v && *v > 0) distance = *v;
      else if (v || values.contains("distance")) bad("distance");
      else return finish(refuse("invalid_request", "Name the distance"));
      break;
    case Kind::place_in_scene: {
      const auto where = token("placement").value_or("origin");
      if (where == "landmark") placement = TrackingCommands::ScenePlacement::landmark;
      else if (where == "ground") placement = TrackingCommands::ScenePlacement::ground;
      else if (where != "origin") bad("placement");
      if ((placement == TrackingCommands::ScenePlacement::landmark) != (request.tracks.size() == 1))
        return finish(refuse("invalid_request", "A landmark placement names one track; the others none"));
      if ((placement == TrackingCommands::ScenePlacement::ground) != request.position.has_value() ||
          (request.position && !finite(*request.position)))
        return finish(refuse("invalid_request", "A ground placement names the plate point x, y (source px)"));
      if (placement != TrackingCommands::ScenePlacement::landmark && request.targets.empty())
        return finish(refuse("invalid_request", "Name the artwork to place"));
      break;
    }
    case Kind::clean_up: {
      if (!tracker->solve) return finish(refuse("operation_failed", "Nothing to clean up: solve the camera first"));
      cleanup = camera_cleanup_defaults(*tracker->solve);
      const std::array<std::pair<const char*, bool*>, 6> flags{{{"bad_frames", &cleanup.bad_frames}, {"worst", &cleanup.worst},
          {"short_lived", &cleanup.short_lived}, {"high_error", &cleanup.high_error},
          {"delete_automatic", &cleanup.delete_automatic}, {"corrected", &cleanup.corrected}}};
      for (const auto& [name, field] : flags)
        if (const auto v = flag(name)) *field = *v;
      for (const auto& [name, field] : std::array<std::pair<const char*, double*>, 3>{{{"bad_frame_px", &cleanup.bad_frame_px},
               {"worst_percent", &cleanup.worst_percent}, {"high_error_px", &cleanup.high_error_px}}})
        if (const auto v = number(name)) *field = *v;
      if (const auto v = integer("short_frames")) cleanup.short_frames = int(std::clamp(*v, -1.0, 1e6));
      if (!valid_camera_cleanup_settings(cleanup)) refused.push_back({{}, "clean_up", "invalid_value"});
      break;
    }
    case Kind::disable_observations: {
      const auto v = integer("pts");
      if (!v) return finish(refuse("invalid_request", "Name the solved source frame pts"));
      if (*v < -0x1p63 || *v >= 0x1p63)
        return finish(refuse("out_of_range", "Source frame pts must fit a signed 64-bit integer"));
      pts = std::int64_t(*v);
      const auto e = token("extent").value_or("observation");
      if (e == "bad_run") extent = TrackingCommands::DisableExtent::bad_run;
      else if (e == "to_end") extent = TrackingCommands::DisableExtent::to_end;
      else if (e != "observation") bad("extent");
      break;
    }
    case Kind::dense_cloud_settings:
      if (request.values.empty()) return finish(refuse("invalid_request", "Name at least one setting"));
      dense.density = enum_of("density", dense_cloud_density_of_name, dense.density);
      if (const auto v = number("min_angle")) {
        if (*v < kDenseCloudMinAngleLow || *v > kDenseCloudMinAngleHigh) bad("min_angle");
        else dense.min_angle = *v;
      }
      break;
    default: break;
  }
  if (!refused.empty()) return finish(refuse("refused_targets", "One or more targets or values are refused; nothing changed"));

  // The frame's plate for the explicit-frame kinds (an exact decode, as API-028's Add Tracking Point).
  std::optional<SourcePlate> plate;
  if (kind == Kind::add_surface || kind == Kind::key_surfaces) {
    const auto* image = document.raster.find_image(document.motion_tracking.footage(owner));
    if (!image) return finish(refuse("not_eligible", "The tracker has no footage"));
    auto shown = plate_at(editor_, *image, request.frame);
    if (shown.refusal) return finish(shown.refusal);
    plate = std::move(shown.plate);
  }

  const auto points_before = tracker->points.size();
  std::unordered_set<Uuid> before;
  for (const auto& node : document.visible_order()) before.insert(node);
  AutomationCommandScope scope(editor_);
  const auto saved_tracks = tracking.selected_tracks(owner);
  ActionResult result{true, {}};
  const auto track = [&](std::size_t i) { return tracks.at(i); };
  switch (kind) {
    case Kind::solve_settings: result = tracking.set_solve_settings(owner, settings, auto_masks); break;
    case Kind::lens:
      result = measured ? tracking.apply_measured_lens(owner, lens, measured->first, measured->second, "Apply Measured Lens")
                        : tracking.set_lens(owner, lens, lens.known ? "Known Lens Calibration" : "No Lens Calibration");
      break;
    case Kind::add_masks: result = tracking.add_masks(owner, targets, mask_mode); break;
    case Kind::set_mask_shape: result = tracking.set_mask_shape(owner, indices.front(), targets.empty() ? Uuid{} : targets.front()); break;
    case Kind::mask_mode: result = tracking.set_mask_mode(owner, indices, mask_mode); break;
    case Kind::move_mask: result = tracking.move_mask(owner, indices.front(), offset); break;
    case Kind::remove_masks: result = tracking.remove_masks(owner, indices); break;
    case Kind::holdout: result = tracking.holdout_from_mask(owner, indices.front()); break;
    case Kind::add_surface: {
      scope.context({owner});
      result = tracking.arm_surface(owner);
      for (std::size_t i = 0; result.ok && i < 4; ++i) result = tracking.pick_surface_corner(request.corners.front()[i], *plate);
      const bool added = result.ok && tracking.selected_tracks(owner).size() == 1 &&
                         session.document.motion_tracking.find(owner)->points.size() > points_before;
      tracking.disarm();
      if (result.ok && !added) result = {false, tracking.progress().message};
      if (result.ok) receipt.created.emplace_back(tracking.selected_tracks(owner).front().text());
      break;
    }
    case Kind::key_surfaces: {
      std::vector<TrackingCommands::SurfaceKey> keys;
      for (std::size_t i = 0; i < tracks.size(); ++i) keys.push_back({tracks[i], request.corners[i]});
      result = tracking.key_surfaces(owner, keys, *plate);
      break;
    }
    case Kind::surface_settings: {
      std::vector<TrackingCommands::SurfaceEdit> edits;
      for (const auto& surface : tracks) edits.push_back({surface, request.region, request.exclusion, model});
      result = tracking.edit_surfaces(owner, edits, model && !request.region && !request.exclusion ? "Set Surface Motion Model"
                                                                                                   : "Edit Tracking Region");
      break;
    }
    case Kind::surface_region: result = tracking.surface_region_from_shape(owner, tracks, targets.front(), exclusion); break;
    case Kind::pin_surface: {
      const TrackRef surface{owner, track(0)};
      result = pin_mode == "envelope" ? tracking.pin_to_surface_envelope(targets, surface)
             : pin_mode == "follow"   ? tracking.follow_surface(targets, surface)
                                      : tracking.pin_to_surface(targets, surface);
      break;
    }
    case Kind::snap_surface: result = tracking.snap_to_surface(targets); break;
    case Kind::stabilize_perspective: result = tracking.stabilize_perspective(owner, track(0)); break;
    case Kind::scene_ground: result = tracking.set_scene_ground(owner, track(0), track(1), track(2)); break;
    case Kind::scene_directions: result = tracking.set_scene_directions(owner, track(0), track(1)); break;
    case Kind::scene_origin: result = tracking.set_scene_origin(owner, track(0)); break;
    case Kind::known_distance: result = tracking.set_known_distance(owner, track(0), track(1), distance); break;
    case Kind::scene_distance: result = tracking.set_scene_distance(owner, distance); break;
    case Kind::reset_scene: result = tracking.reset_scene_alignment(owner); break;
    case Kind::place_in_scene:
      result = tracking.place_in_scene(owner, targets, placement, tracks.empty() ? Uuid{} : track(0), request.position);
      break;
    case Kind::clean_up: result = tracking.clean_up_camera_tracks(owner, cleanup); break;
    case Kind::disable_observations: result = tracking.disable_observations(owner, tracks, pts, extent); break;
    case Kind::make_manual: result = tracking.make_manual(owner, tracks); break;
    case Kind::delete_automatic: result = tracking.delete_automatic_tracks(owner); break;
    case Kind::dense_cloud_settings: result = tracking.set_dense_cloud_settings(owner, dense); break;
    case Kind::scene_layer: result = tracking.set_layer_3d(owner, targets.empty() ? Uuid{} : targets.front()); break;
  }
  tracking.select_tracks(owner, saved_tracks);
  if (result.ok && kind != Kind::add_surface)
    for (const auto& node : session.document.visible_order())
      if (!before.contains(node)) receipt.created.emplace_back(node.text());
  const auto outcome = scope.finish(result.ok);
  if (!result.ok) {
    receipt.created.clear();
    return finish(refuse("operation_failed", result.message));
  }
  receipt.committed = true;
  receipt.history_recorded = outcome.recorded;
  receipt.label = outcome.label;
  receipt.message = tracking.progress().message;
  return finish();
}
}  // namespace vecto::core
