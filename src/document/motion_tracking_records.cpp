#include "motion_tracking_codec.hpp"
#include "camera_solve_codec.hpp"
#include "serialization_json_value.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/motion_tracking.hpp"
#include <charconv>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
namespace vecto::core {
namespace {
void text(std::ostream& out, std::string_view value) {
  out << '"';
  for (unsigned char c : value) {
    if (c == '"' || c == '\\') out << '\\' << char(c);
    else if (c < 32) { const char* hex = "0123456789abcdef"; out << "\\u00" << hex[c >> 4] << hex[c & 15]; }
    else out << char(c);
  }
  out << '"';
}
void frame(std::ostream& out, const SourceFrameId& f) {
  // Decimal strings preserve the full signed 64-bit source PTS in JSON readers.
  out << "{\"pts\":\"" << f.pts << "\",\"end\":\"" << f.end_pts << "\",\"origin\":\"" << f.origin_pts
      << "\",\"num\":" << f.time_base_num << ",\"den\":" << f.time_base_den << ",\"stream\":" << f.stream << '}';
}
void source(std::ostream& out, const TrackingSourceIdentity& s) {
  out << "{\"asset\":"; text(out, s.asset.text()); out << ",\"digest\":"; text(out, s.digest);
  out << ",\"interpretation\":"; text(out, s.interpretation);
  out << ",\"stream\":" << s.stream << ",\"num\":" << s.time_base_num << ",\"den\":" << s.time_base_den
      << ",\"width\":" << s.width << ",\"height\":" << s.height << ",\"orientation\":" << s.orientation
      << ",\"aspect_num\":" << s.aspect_num << ",\"aspect_den\":" << s.aspect_den << ",\"window\":[";
  for (std::size_t i = 0; i < s.window.size(); ++i) { if (i) out << ','; out << s.window[i]; }
  out << "]}";
}
const Json& member(const Json& j, std::string_view key, Json::Kind kind) {
  const auto* p = j.member(key);
  if (j.kind != Json::Kind::object || !p || p->kind != kind) throw std::runtime_error("Invalid tracking field: " + std::string(key));
  return *p;
}
const std::string& string(const Json& j, std::string_view key, std::size_t limit = 65536) {
  const auto& s = member(j, key, Json::Kind::string).string;
  if (s.size() > limit) throw std::runtime_error("Tracking text exceeds limit");
  return s;
}
Uuid id(const Json& j, std::string_view key) {
  const auto& s = string(j, key); if (!is_uuid_v7(s)) throw std::runtime_error("Invalid tracking UUID"); return Uuid{s};
}
double number(const Json& j, std::string_view key) {
  const auto n = member(j, key, Json::Kind::number).number;
  if (!std::isfinite(n)) throw std::runtime_error("Nonfinite tracking value");
  return n;
}
int integer(const Json& j, std::string_view key, int low, int high) {
  const auto n = number(j, key);
  if (n < low || n > high || n != std::floor(n)) throw std::runtime_error("Invalid tracking integer");
  return static_cast<int>(n);
}
template<class T> T decimal(const Json& j, std::string_view key) {
  const auto& s = string(j, key); T n{}; const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), n);
  if (error != std::errc{} || end != s.data() + s.size()) throw std::runtime_error("Invalid tracking timestamp/revision");
  return n;
}
SourceFrameId read_frame(const Json& j) {
  SourceFrameId f{decimal<std::int64_t>(j,"pts"), decimal<std::int64_t>(j,"end"), integer(j,"num",1,INT32_MAX),
      integer(j,"den",1,INT32_MAX), integer(j,"stream",0,INT32_MAX), decimal<std::int64_t>(j,"origin")};
  if (f.end_pts <= f.pts) throw std::runtime_error("Invalid source frame interval");
  return f;
}
TrackingExtent pair(const Json& j, std::string_view key) {
  const auto& values = member(j, key, Json::Kind::array).array;
  if (values.size() != 2 || values[0].kind != Json::Kind::number || values[1].kind != Json::Kind::number ||
      !std::isfinite(values[0].number) || !std::isfinite(values[1].number)) throw std::runtime_error("Invalid tracking pair: " + std::string(key));
  return {values[0].number, values[1].number};
}
void polygon(std::ostream& out, const std::vector<Point>& points) {
  out << '[';
  for (std::size_t i = 0; i < points.size(); ++i) out << (i ? "," : "") << points[i].x << ',' << points[i].y;
  out << ']';
}
std::vector<Point> read_polygon(const Json& j, std::string_view key) {
  const auto& values = member(j, key, Json::Kind::array).array;
  if (values.size() % 2 || values.size() > 2 * kSurfacePolygonLimit) throw std::runtime_error("Invalid surface polygon");
  std::vector<Point> points;
  for (std::size_t i = 0; i < values.size(); i += 2) {
    if (values[i].kind != Json::Kind::number || values[i + 1].kind != Json::Kind::number) throw std::runtime_error("Invalid surface polygon");
    points.push_back({values[i].number, values[i + 1].number});
  }
  return points;
}
std::shared_ptr<const SurfaceTrackSettings> read_surface(const Json& j) {
  SurfaceTrackSettings settings;
  settings.region = read_polygon(j, "region"); settings.exclusion = read_polygon(j, "exclusion");
  const auto model = surface_model_of_name(string(j, "model"));
  if (!model) throw std::runtime_error("Unknown surface motion model");
  settings.model = *model;
  if (!valid_surface_settings(settings)) throw std::runtime_error("Invalid surface track settings");
  return std::make_shared<const SurfaceTrackSettings>(std::move(settings));
}
std::array<Point, 4> read_corners(const Json& j) {
  const auto& values = member(j, "corners", Json::Kind::array).array;
  if (values.size() != 8) throw std::runtime_error("Invalid surface key corners");
  std::array<Point, 4> corners{};
  for (std::size_t i = 0; i < 4; ++i) {
    if (values[2 * i].kind != Json::Kind::number || values[2 * i + 1].kind != Json::Kind::number ||
        !std::isfinite(values[2 * i].number) || !std::isfinite(values[2 * i + 1].number)) throw std::runtime_error("Invalid surface key corners");
    corners[i] = {values[2 * i].number, values[2 * i + 1].number};
  }
  return corners;
}
TrackingSourceIdentity read_source(const Json& j) {
  TrackingSourceIdentity s; s.asset = id(j,"asset"); s.digest = string(j,"digest"); s.interpretation = string(j,"interpretation");
  s.stream = integer(j,"stream",0,INT32_MAX); s.time_base_num = integer(j,"num",1,INT32_MAX); s.time_base_den = integer(j,"den",1,INT32_MAX);
  s.width = integer(j,"width",1,65536); s.height = integer(j,"height",1,65536); s.orientation = integer(j,"orientation",1,8);
  s.aspect_num = integer(j,"aspect_num",1,INT32_MAX); s.aspect_den = integer(j,"aspect_den",1,INT32_MAX);
  const auto& window = member(j,"window",Json::Kind::array).array;
  if (window.size() != s.window.size()) throw std::runtime_error("Invalid source window");
  for (std::size_t i = 0; i < window.size(); ++i) {
    const auto& v = window[i];
    if (v.kind != Json::Kind::number || !std::isfinite(v.number) || v.number < INT32_MIN || v.number > INT32_MAX || std::floor(v.number) != v.number)
      throw std::runtime_error("Invalid source window coordinate");
    s.window[i] = static_cast<int>(v.number);
  }
  return s;
}
}
std::string encode_motion_trackers(const Document& document) {
  std::ostringstream out; out << std::setprecision(17) << "{\"version\":5,\"resources\":[";
  // Immutable compressed payloads are written once (copies share them) and never recompressed.
  std::unordered_map<const TrackSamples*, std::size_t> indices;
  for (const auto& tracker : document.motion_tracking.all()) for (const auto& p : tracker.points)
    if (p.samples && indices.emplace(p.samples.get(), indices.size()).second)
      out << (indices.size() > 1 ? "," : "") << '"' << tracking_payload_text(p.samples->encoded) << '"';
  out << "],\"trackers\":["; bool first_tracker = true;
  for (const auto& tracker : document.motion_tracking.all()) {
    if (!first_tracker) out << ',';
    first_tracker = false;
    out << "{\"owner\":"; text(out,tracker.owner.text());
    out << ",\"source\":"; source(out,tracker.source); out << ",\"algorithm\":"; text(out,tracker.algorithm);
    if (!tracker.masks.empty()) {
      out << ",\"masks\":[";
      for (std::size_t i = 0; i < tracker.masks.size(); ++i) {
        out << (i ? "," : "") << "{\"shape\":"; text(out, tracker.masks[i].shape.text());
        out << ",\"mode\":"; text(out, tracking_mask_mode_name(tracker.masks[i].mode)); out << '}';
      }
      out << ']';
    }
    if (tracker.auto_masks != TrackingAutoMasks::off) {
      out << ",\"auto_masks\":";
      text(out, tracking_auto_masks_name(tracker.auto_masks));
    }
    if (tracker.lens != TrackingLens{}) {
      const auto& l = tracker.lens;
      out << ",\"lens\":{\"known\":" << (l.known ? "true" : "false") << ",\"focal\":" << l.focal << ",\"center\":[" << l.center.x << ','
          << l.center.y << "],\"k1\":" << l.k1 << ",\"k2\":" << l.k2;
      // TRACK-004 terms only when used (absent: brown-conrady-1, k3 = p1 = p2 = 0).
      if (l.model != LensModelKind::brown_conrady) { out << ",\"model\":"; text(out, lens_model_id(l.model)); }
      if (l.k3 != 0) out << ",\"k3\":" << l.k3;
      if (l.p1 != 0 || l.p2 != 0) out << ",\"p1\":" << l.p1 << ",\"p2\":" << l.p2;
      out << '}';
    }
    if (tracker.solve_settings != CameraSolveSettings{}) {
      const auto& c = tracker.solve_settings;
      out << ",\"solve_settings\":{\"mode\":"; text(out, camera_solve_mode_name(c.mode));
      out << ",\"features\":" << c.features << ",\"distortion\":" << (c.estimate_distortion ? "true" : "false") << '}';
    }
    // Dense Point Cloud settings (TRACK-005): written only when they differ from the defaults.
    if (tracker.dense != DenseCloudSettings{}) {
      out << ",\"dense\":{\"density\":";
      text(out, dense_cloud_density_name(tracker.dense.density));
      out << ",\"min_angle\":" << tracker.dense.min_angle << '}';
    }
    if (tracker.solve) out << ",\"solve\":\"" << encode_camera_solve(*tracker.solve) << '"';
    else if (tracker.stale_solve) out << ",\"stale_solve\":\"" << tracker.stale_solve << '"';
    if (!tracker.layer_3d.empty()) {  // the 3D Layer picked for the tracker's 3-D content
      out << ",\"layer_3d\":";
      text(out, tracker.layer_3d.text());
    }
    if (tracker.scene != CameraSceneAlignment{}) {  // scene alignment (TRACK-003 T3b): picked landmarks, never a transform
      const auto& a = tracker.scene;
      out << ",\"scene\":{\"orientation\":"; text(out, scene_orientation_name(a.orientation));
      for (const auto& [key, value] : {std::pair{"origin", &a.origin}, {"basis", &a.basis}, {"axis", &a.axis}, {"plane", &a.plane}, {"distance_a", &a.distance_a},
                                       {"distance_b", &a.distance_b}}) { out << ",\"" << key << "\":"; text(out, value->empty() ? "" : value->text()); }
      out << ",\"distance\":" << a.distance << ",\"anchor\":[" << a.anchor.x << ',' << a.anchor.y << "]}";
    }
    out << ",\"frames\":";
    if (tracker.frames) out << '"' << tracking_payload_text(tracker.frames->encoded) << '"'; else out << "null";
    out << ",\"points\":["; bool first_point = true;
    for (const auto& p : tracker.points) {
      if (!first_point) out << ',';
      first_point = false;
      out << "{\"id\":"; text(out,p.id.text()); out << ",\"name\":"; text(out,p.name);
      out << ",\"enabled\":" << (p.enabled ? "true" : "false") << ",\"locked\":" << (p.locked ? "true" : "false")
          << ",\"key_smooth\":" << p.key_smooth << ",\"seed_frame\":"; frame(out,p.seed_frame);
      out << ",\"x\":" << p.seed.x << ",\"y\":" << p.seed.y << ",\"pattern\":[" << p.pattern.x << ',' << p.pattern.y
          << "],\"search\":[" << p.search.x << ',' << p.search.y << "],\"attach\":[" << p.attach.x << ',' << p.attach.y
          << "],\"revision\":\"" << p.input_revision << "\",\"samples\":";
      if (p.samples) out << indices.at(p.samples.get()); else out << "null";
      if (p.automatic) out << ",\"automatic\":true";
      if (p.cleanup_keys) out << ",\"cleanup_keys\":\"" << p.cleanup_keys << '"';
      if (p.surface) {
        out << ",\"surface\":{\"region\":"; polygon(out, p.surface->region); out << ",\"exclusion\":"; polygon(out, p.surface->exclusion);
        out << ",\"model\":"; text(out, surface_model_name(p.surface->model)); out << '}';
      }
      out << ",\"anchors\":[";
      for (std::size_t i = 0; i < p.anchors.size(); ++i) {
        if (i) out << ',';
        const auto& a = p.anchors[i]; out << "{\"frame\":"; frame(out,a.frame);
        out << ",\"x\":" << a.position.x << ",\"y\":" << a.position.y << ",\"stamp\":\"" << a.stamp << '"';
        if (p.surface) { out << ",\"corners\":"; polygon(out, {a.corners.begin(), a.corners.end()}); }
        out << '}';
      }
      out << "],\"provenance\":[";
      for (std::size_t i = 0; i < p.provenance.size(); ++i) {
        const auto& v = p.provenance[i];
        out << (i ? "," : "") << "{\"begin\":\"" << v.begin_pts << "\",\"end\":\"" << v.end_pts << "\",\"pattern\":[" << v.pattern.x << ','
            << v.pattern.y << "],\"search\":[" << v.search.x << ',' << v.search.y << "],\"reference\":\"" << v.reference_pts
            << "\",\"reacquired\":" << (v.reacquired ? "true" : "false") << ",\"reacquired_at\":\"" << v.reacquired_pts << "\",\"keys\":\""
            << v.keys << "\",\"key_smooth\":" << v.key_smooth << ",\"blend_key\":\"" << v.blend_key << "\",\"blend\":" << v.blend;
        if (v.masks) out << ",\"masks\":\"" << v.masks << '"';
        if (v.lens) out << ",\"lens\":\"" << v.lens << '"';
        out << '}';
      }
      out << "]}";
    }
    out << "]}";
  }
  out << "]}"; return out.str();
}
bool decode_motion_trackers(Document& document, const Json& json, std::string& error) {
  try {
    if (integer(json,"version",5,5) != 5) throw std::runtime_error("Unknown tracking version");
    const auto& encoded = member(json,"resources",Json::Kind::array).array;
    const auto& trackers = member(json,"trackers",Json::Kind::array).array;
    // kTrackingPointLimit bounds each tracker (as on edit); the document total is bounded
    // by the memory ledger. Every payload belongs to at least one track.
    std::size_t total{};
    for (const auto& j : trackers) {
      const auto& points = member(j,"points",Json::Kind::array).array;
      if (points.size() > kTrackingPointLimit) throw std::runtime_error("Too many tracking points");
      total += points.size();
    }
    if (encoded.size() > total) throw std::runtime_error("Too many tracking resources");
    for (const auto& r : encoded) if (r.kind != Json::Kind::string) throw std::runtime_error("Invalid tracking payload");
    // A payload shared by copied trackers decodes once against equal frame tables.
    std::vector<std::pair<std::shared_ptr<const TrackSamples>, std::shared_ptr<const TrackingFrameTable>>> decoded(encoded.size());
    for (const auto& j : trackers) {
      MotionTrackerIntent t; t.owner = id(j,"owner"); t.source = read_source(member(j,"source",Json::Kind::object));
      t.algorithm = string(j,"algorithm");
      const auto* frames = j.member("frames"); if (!frames) throw std::runtime_error("Missing tracking frame table");
      if (frames->kind == Json::Kind::string) t.frames = decode_tracking_frames(frames->string);
      else if (frames->kind != Json::Kind::null) throw std::runtime_error("Invalid tracking frame table");
      if (const auto* masks = j.member("masks")) {
        if (masks->kind != Json::Kind::array || masks->array.size() > kTrackingMaskLimit) throw std::runtime_error("Invalid analysis masks");
        for (const auto& m : masks->array) {
          const auto& shape = string(m, "shape");
          if (!shape.empty() && !is_uuid_v7(shape)) throw std::runtime_error("Invalid analysis mask shape");
          const auto mode = tracking_mask_mode_of_name(string(m, "mode"));
          if (!mode) throw std::runtime_error("Unknown analysis mask mode");
          t.masks.push_back({shape.empty() ? Uuid{} : Uuid{shape}, *mode});
        }
      }
      if (j.member("auto_masks")) {
        const auto auto_masks = tracking_auto_masks_of_name(string(j, "auto_masks"));
        if (!auto_masks) throw std::runtime_error("Unknown auto masks mode");
        t.auto_masks = *auto_masks;
      }
      if (const auto* lens = j.member("lens")) {
        if (lens->kind != Json::Kind::object) throw std::runtime_error("Invalid lens calibration");
        const auto center = pair(*lens, "center");
        t.lens = {member(*lens, "known", Json::Kind::boolean).boolean, number(*lens, "focal"), {center.x, center.y}, number(*lens, "k1"),
            number(*lens, "k2")};
        if (lens->member("model")) {
          const auto model = lens_model_of_id(string(*lens, "model"));
          if (!model) throw std::runtime_error("Unknown lens model");
          t.lens.model = *model;
        }
        if (lens->member("k3")) t.lens.k3 = number(*lens, "k3");
        if (lens->member("p1") || lens->member("p2")) { t.lens.p1 = number(*lens, "p1"); t.lens.p2 = number(*lens, "p2"); }
      }
      if (const auto* settings = j.member("solve_settings")) {
        if (settings->kind != Json::Kind::object) throw std::runtime_error("Invalid camera solve settings");
        const auto mode = camera_solve_mode_of_name(string(*settings, "mode"));
        if (!mode) throw std::runtime_error("Unknown camera solve mode");
        t.solve_settings = {*mode, integer(*settings, "features", kCameraSolveFeaturesMin, kCameraSolveFeaturesMax),
            member(*settings, "distortion", Json::Kind::boolean).boolean};
      }
      if (const auto* dense = j.member("dense")) {
        if (dense->kind != Json::Kind::object) throw std::runtime_error("Invalid dense point cloud settings");
        const auto density = dense_cloud_density_of_name(string(*dense, "density"));
        if (!density) throw std::runtime_error("Unknown dense point cloud density");
        t.dense = {*density, number(*dense, "min_angle")};
        if (!valid_dense_cloud_settings(t.dense)) throw std::runtime_error("Invalid dense point cloud settings");
      }
      if (j.member("solve")) {
        // A solve of another version is a stale derived result: dropped, the tracker says so.
        const auto& payload = string(j, "solve", kTrackingResourceBudget * 2);
        if (const auto other = camera_solve_other_version(payload)) t.stale_solve = std::max<std::uint64_t>(*other, 1);
        else t.solve = decode_camera_solve(payload);
      } else if (j.member("stale_solve")) t.stale_solve = decimal<std::uint64_t>(j, "stale_solve");
      if (j.member("layer_3d")) {
        const auto& layer = string(j, "layer_3d");
        if (!is_uuid_v7(layer)) throw std::runtime_error("Invalid tracker 3D Layer");
        t.layer_3d = Uuid{layer};
      }
      if (const auto* scene = j.member("scene")) {
        if (scene->kind != Json::Kind::object) throw std::runtime_error("Invalid scene alignment");
        const auto orientation = scene_orientation_of_name(string(*scene, "orientation"));
        if (!orientation) throw std::runtime_error("Unknown scene orientation");
        const auto pick = [&](std::string_view key) {
          const auto& text = string(*scene, key);
          if (!text.empty() && !is_uuid_v7(text)) throw std::runtime_error("Invalid scene alignment landmark");
          return text.empty() ? Uuid{} : Uuid{text};
        };
        const auto anchor = pair(*scene, "anchor");
        t.scene = {*orientation, pick("origin"), pick("basis"), pick("axis"), pick("plane"), pick("distance_a"), pick("distance_b"), number(*scene, "distance"),
                   {anchor.x, anchor.y}};
      }
      const auto& points = member(j,"points",Json::Kind::array).array;
      for (const auto& value : points) {
        PointTrackIntent p; p.id = id(value,"id"); p.name = string(value,"name"); p.enabled = member(value,"enabled",Json::Kind::boolean).boolean;
        p.locked = member(value,"locked",Json::Kind::boolean).boolean; p.key_smooth = integer(value,"key_smooth",0,kTrackingKeySmoothMax);
        p.seed_frame = read_frame(member(value,"seed_frame",Json::Kind::object)); p.seed = {number(value,"x"),number(value,"y")};
        p.pattern = pair(value,"pattern"); p.search = pair(value,"search"); p.input_revision = decimal<std::uint64_t>(value,"revision");
        const auto attach = pair(value,"attach"); p.attach = {attach.x, attach.y};
        const auto* samples = value.member("samples"); if (!samples) throw std::runtime_error("Missing tracking samples");
        if (samples->kind != Json::Kind::null) {
          if (!t.frames || encoded.empty()) throw std::runtime_error("Tracking samples without a frame table");
          const auto index = static_cast<std::size_t>(integer(value,"samples",0,static_cast<int>(encoded.size())-1));
          auto& [shared, table] = decoded[index];
          if (!shared || !same_tracking_frames(table, t.frames)) { shared = decode_tracking_samples(encoded[index].string, *t.frames); table = t.frames; }
          p.samples = shared;
        }
        if (const auto* automatic = value.member("automatic")) {
          if (automatic->kind != Json::Kind::boolean) throw std::runtime_error("Invalid automatic track flag");
          p.automatic = automatic->boolean;
        }
        if (value.member("cleanup_keys")) p.cleanup_keys = decimal<std::uint64_t>(value,"cleanup_keys");
        if (const auto* surface = value.member("surface")) {
          if (surface->kind != Json::Kind::object) throw std::runtime_error("Invalid surface track settings");
          p.surface = read_surface(*surface);
        }
        const auto& anchors = member(value,"anchors",Json::Kind::array).array;
        if (anchors.size() > kTrackingObservationLimit) throw std::runtime_error("Too many manual anchors");
        p.anchors.reserve(anchors.size());
        for (const auto& a : anchors) {
          p.anchors.push_back({read_frame(member(a,"frame",Json::Kind::object)), {number(a,"x"),number(a,"y")}, decimal<std::uint64_t>(a,"stamp")});
          if (p.surface) p.anchors.back().corners = read_corners(a);
        }
        const auto& provenance = member(value,"provenance",Json::Kind::array).array;
        if (provenance.size() > kTrackingObservationLimit) throw std::runtime_error("Too many tracking provenance spans");
        p.provenance.reserve(provenance.size());
        for (const auto& v : provenance) {
          p.provenance.push_back({decimal<std::int64_t>(v,"begin"), decimal<std::int64_t>(v,"end"), pair(v,"pattern"), pair(v,"search"),
              decimal<std::int64_t>(v,"reference"), member(v,"reacquired",Json::Kind::boolean).boolean, decimal<std::uint64_t>(v,"keys"),
              integer(v,"key_smooth",0,kTrackingKeySmoothMax), decimal<std::int64_t>(v,"reacquired_at"), decimal<std::uint64_t>(v,"blend_key"),
              integer(v,"blend",0,kTrackingKeySmoothMax)});
          if (v.member("masks")) p.provenance.back().masks = decimal<std::uint64_t>(v, "masks");
          if (v.member("lens")) p.provenance.back().lens = decimal<std::uint64_t>(v, "lens");
        }
        t.points.push_back(std::move(p));
      }
      if (document.motion_tracking.find(t.owner) || !document.motion_tracking.set(std::move(t))) throw std::runtime_error("Invalid or duplicate Motion Tracker");
    }
    return true;
  } catch (const std::exception& e) { error = e.what(); return false; }
}
} // namespace vecto::core
