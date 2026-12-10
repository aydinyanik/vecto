// GAME-034: validation of chunks CLIP (clip and bounds shapes) and PNTS (attach points)
// (runtime/spec/format.md, section 23).

#include "clip_validate.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace vecto_runtime {

namespace {

class ClipValidator final {
 public:
  ClipValidator(const Character& character, LoadStatus& status) : character_(character), status_(status) {}

  bool run() {
    return features() && shapes() && contours() && clip_slots() && attach_points();
  }

 private:
  bool fail(const std::string& message) {
    status_.error = LoadError::invalid_data;
    status_.message = message;
    return false;
  }

  bool text(std::uint32_t index) const {
    return index < character_.string_count() && !character_.string(index).empty();
  }

  std::string label(const char* kind, std::uint32_t index, std::uint32_t name) const {
    std::string where = std::string(kind) + " " + std::to_string(index);
    if (name < character_.string_count()) {
      where += " '" + std::string(character_.string(name)) + "'";
    }
    return where;
  }

  bool features() {
    bool clips = false;
    for (std::uint32_t index = 0; index < character_.shape_count(); ++index) {
      clips = clips || character_.shape(index).kind == static_cast<std::uint32_t>(ShapeKind::clip);
    }
    const std::uint64_t listed = character_.required_features() | character_.optional_features();
    if (clips && (character_.required_features() & feature::clips_and_bounds) == 0) {
      return fail("the file holds a clip but does not list feature clips_and_bounds in required_features");
    }
    if (character_.shape_count() > 0 && (listed & feature::clips_and_bounds) == 0) {
      return fail("the file holds bounds but does not list feature clips_and_bounds");
    }
    if (character_.attach_point_count() > 0 && (listed & feature::attach_points) == 0) {
      return fail("the file holds attach points but does not list feature attach_points");
    }
    return true;
  }

  // Unique among the records of one kind.
  bool unique(std::vector<std::string_view> values, const std::string& what) {
    std::sort(values.begin(), values.end());
    if (std::adjacent_find(values.begin(), values.end()) != values.end()) {
      return fail("two " + what);
    }
    return true;
  }

  bool shapes() {
    std::uint32_t next_contour = 0;
    std::uint32_t next_slot = 0;
    std::vector<std::string_view> ids;
    std::vector<std::string_view> clip_names;
    std::vector<std::string_view> bounds_names;
    for (std::uint32_t index = 0; index < character_.shape_count(); ++index) {
      const ShapeRecord shape = character_.shape(index);
      const std::string where = label("shape", index, shape.name);
      if (!text(shape.id) || !text(shape.name)) {
        return fail(where + ": id and name must be non-empty strings");
      }
      if (shape.node >= character_.node_count()) {
        return fail(where + ": node is out of range");
      }
      if (shape.kind > static_cast<std::uint32_t>(ShapeKind::bounds)) {
        return fail(where + ": unknown kind " + std::to_string(shape.kind));
      }
      if (shape.fill_rule > static_cast<std::uint32_t>(ShapeFillRule::even_odd)) {
        return fail(where + ": unknown fill_rule " + std::to_string(shape.fill_rule));
      }
      if (shape.contour_count == 0 || shape.first_contour != next_contour) {
        return fail(where + ": contours must follow the previous shape's and number at least one");
      }
      next_contour += shape.contour_count;
      if (next_contour > character_.shape_contour_count()) {
        return fail(where + ": contours run past the contour table");
      }
      const bool clip = shape.kind == static_cast<std::uint32_t>(ShapeKind::clip);
      if (clip && !bounds_names.empty()) {
        return fail(where + ": every clip comes before every bounds shape");
      }
      if (shape.first_slot != next_slot || (clip ? shape.slot_count == 0 : shape.slot_count != 0)) {
        return fail(where + ": a clip lists at least one slot after the previous clip's; bounds list none");
      }
      next_slot += shape.slot_count;
      if (next_slot > character_.clip_slot_count()) {
        return fail(where + ": slots run past the clip slot table");
      }
      if (clip) {
        std::uint32_t points = 0;
        for (std::uint32_t contour = 0; contour < shape.contour_count; ++contour) {
          points += character_.shape_contour(shape.first_contour + contour).point_count;
        }
        if (points > kMaximumClipPoints) {
          return fail(where + ": a clip has at most " + std::to_string(kMaximumClipPoints) + " points");
        }
      }
      ids.push_back(character_.string(shape.id));
      (clip ? clip_names : bounds_names).push_back(character_.string(shape.name));
    }
    if (next_contour != character_.shape_contour_count() || next_slot != character_.clip_slot_count()) {
      return fail("CLIP holds contours or clip slots no shape uses");
    }
    return unique(ids, "shapes share an id") && unique(clip_names, "clips share a name") &&
           unique(bounds_names, "bounds share a name");
  }

  bool contours() {
    std::uint32_t next_point = 0;
    for (std::uint32_t index = 0; index < character_.shape_contour_count(); ++index) {
      const ShapeContourRecord contour = character_.shape_contour(index);
      if (contour.first_point != next_point || contour.point_count < 3) {
        return fail("shape contour " + std::to_string(index) +
                    ": points must follow the previous contour's and number at least three");
      }
      next_point += contour.point_count;
      if (next_point > character_.shape_point_count()) {
        return fail("shape contour " + std::to_string(index) + ": points run past the point table");
      }
    }
    if (next_point != character_.shape_point_count()) {
      return fail("CLIP holds points no contour uses");
    }
    for (std::uint32_t index = 0; index < character_.shape_point_count(); ++index) {
      const ShapePointRecord point = character_.shape_point(index);
      if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
        return fail("shape point " + std::to_string(index) + " is not finite");
      }
    }
    return true;
  }

  // Each clip's slots ascend; a slot is clipped by at most one clip.
  bool clip_slots() {
    std::vector<bool> clipped(character_.slot_count(), false);
    for (std::uint32_t index = 0; index < character_.shape_count(); ++index) {
      const ShapeRecord shape = character_.shape(index);
      for (std::uint32_t entry = 0; entry < shape.slot_count; ++entry) {
        const std::uint32_t slot = character_.clip_slot(shape.first_slot + entry);
        const std::string where = label("shape", index, shape.name);
        if (slot >= character_.slot_count()) {
          return fail(where + ": a clipped slot is out of range");
        }
        if (entry > 0 && slot <= character_.clip_slot(shape.first_slot + entry - 1)) {
          return fail(where + ": clipped slots must ascend");
        }
        if (clipped[slot]) {
          return fail(where + ": slot " + std::to_string(slot) + " is clipped by two clips");
        }
        clipped[slot] = true;
      }
    }
    return true;
  }

  bool attach_points() {
    std::vector<std::string_view> ids;
    std::vector<std::string_view> names;
    for (std::uint32_t index = 0; index < character_.attach_point_count(); ++index) {
      const AttachPointRecord point = character_.attach_point(index);
      const std::string where = label("attach point", index, point.name);
      if (!text(point.id) || !text(point.name)) {
        return fail(where + ": id and name must be non-empty strings");
      }
      if (point.node >= character_.node_count()) {
        return fail(where + ": node is out of range");
      }
      if (character_.node(point.node).kind == static_cast<std::uint32_t>(NodeKind::external_target)) {
        return fail(where + ": an attach point cannot be an external target");
      }
      ids.push_back(character_.string(point.id));
      names.push_back(character_.string(point.name));
    }
    return unique(ids, "attach points share an id") && unique(names, "attach points share a name");
  }

  const Character& character_;
  LoadStatus& status_;
};

}  // namespace

bool validate_clips(const Character& character, LoadStatus& status) {
  return ClipValidator(character, status).run();
}

}  // namespace vecto_runtime
