#include "vecto/core/layout.hpp"
#include "vecto/core/attachment.hpp"
#include "vecto/core/primitive_frame.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <cmath>
#include <functional>

namespace vecto::core {
namespace {
Rect unite(Rect a, Rect b) {
  const auto x = std::min(a.x, b.x), y = std::min(a.y, b.y);
  return {x, y, std::max(a.x + a.width, b.x + b.width) - x,
                std::max(a.y + a.height, b.y + b.height) - y};
}
Rect mapped(Rect r, AffineTransform m) {
  const auto p = transform_point(m, {r.x, r.y});
  Rect result{p.x, p.y, 0, 0};
  for (const auto q : {Point{r.x + r.width, r.y}, Point{r.x, r.y + r.height},
                       Point{r.x + r.width, r.y + r.height}}) {
    const auto t = transform_point(m, q);
    result = unite(result, {t.x, t.y, 0, 0});
  }
  return result;
}
Rect intrinsic(const Document& doc, const Uuid& id, unsigned depth) {
  if (depth > 128) return {};
  if (const auto* l = layout_of(doc, id)) return {0, 0, l->settings.width, l->settings.height};
  if (const auto* r = doc.raster.find_image(id)) return {-r->width / 2, -r->height / 2, r->width, r->height};
  if (const auto* p = doc.find_primitive(id)) return primitive_reference_frame(*p);
  if (const auto* t = doc.find_text(id)) {
    if (t->layout_mode == TextLayoutMode::area) return {0, 0, t->frame_width, t->frame_height};
    const auto& f = t->layout_item;
    return {f.frame_x, f.frame_y, f.frame_width, f.frame_height};
  }
  if (const auto* path = doc.find_path(id)) {
    std::optional<Rect> bounds;
    const auto add = [&](Point p) { const Rect r{p.x, p.y, 0, 0}; bounds = bounds ? unite(*bounds, r) : r; };
    for (const auto& contour : path->contours) {
      for (const auto& a : contour.anchors) add(a.position);
      const auto n = contour.anchors.size();
      if (n < 2) continue;
      for (std::size_t i = 0; i < n - (contour.closed ? 0 : 1); ++i) {
        const auto& a = contour.anchors[i]; const auto& b = contour.anchors[(i + 1) % n];
        const auto p = a.position, s = b.position;
        const auto q = a.outgoing ? Point{p.x + a.outgoing->x, p.y + a.outgoing->y} : p;
        const auto r = b.incoming ? Point{s.x + b.incoming->x, s.y + b.incoming->y} : s;
        const auto at = [&](double t) {
          const auto u = 1 - t;
          add({u*u*u*p.x + 3*u*u*t*q.x + 3*u*t*t*r.x + t*t*t*s.x,
               u*u*u*p.y + 3*u*u*t*q.y + 3*u*t*t*r.y + t*t*t*s.y});
        };
        const auto extrema = [&](double v0, double v1, double v2, double v3) {
          const double a2 = -v0 + 3*v1 - 3*v2 + v3, b2 = 2*(v0 - 2*v1 + v2), c2 = v1 - v0;
          const auto test = [&](double t) { if (t > 0 && t < 1) at(t); };
          if (std::abs(a2) < 1e-12) { if (std::abs(b2) > 1e-12) test(-c2/b2); }
          else if (const auto d = b2*b2 - 4*a2*c2; d >= 0) {
            test((-b2 + std::sqrt(d))/(2*a2)); test((-b2 - std::sqrt(d))/(2*a2));
          }
        };
        extrema(p.x,q.x,r.x,s.x); extrema(p.y,q.y,r.y,s.y);
      }
    }
    return bounds.value_or(Rect{});
  }
  std::optional<Rect> bounds;
  if (const auto* instance = doc.find_instance(id)) return intrinsic(doc, instance->source, depth + 1);
  if (const auto* children = doc.children_of(id)) for (const auto& child : *children) {
    const auto* transform = doc.transform_of(child);
    if (!transform) continue;
    const auto frame = mapped(intrinsic(doc, child, depth + 1), attachment_local_matrix(doc, child));
    bounds = bounds ? unite(*bounds, frame) : frame;
  }
  return bounds.value_or(Rect{});
}
} // namespace

Rect layout_intrinsic_frame(const Document& doc, const Uuid& id) { return intrinsic(doc, id, 0); }

Uuid layout_content_source(const Document& doc, const Uuid& owner) {
  auto id = owner;
  for (unsigned depth = 0; depth < 128; ++depth) {
    const auto* object = doc.object_of(id);
    const auto* children = doc.children_of(id);
    if (!object || !object->layout_item.wraps_content || !children || children->size() != 1 ||
        layout_of(doc, id)) break;
    id = children->front();
  }
  return id;
}

bool layout_resize_supported(const Document& doc, const Uuid& owner) noexcept {
  const auto id = layout_content_source(doc, owner);
  if (layout_of(doc, id)) return true;
  if (const auto* text = doc.find_text(id)) return !text->path_binding;
  if (const auto* p = doc.find_primitive(id)) return primitive_supports_frame_resize(p->kind);
  return false;
}
} // namespace vecto::core
