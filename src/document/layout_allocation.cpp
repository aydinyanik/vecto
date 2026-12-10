#include "vecto/core/layout.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/layout_channels.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "../evaluation/effector_field_evaluator.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <span>
#include <deque>
#include <mutex>

namespace vecto::core {
struct LayoutEvaluationCache {
  EvalContext fields;
  bool layout_fields{true};
  LayoutEvaluationCache* previous{};  // the binding this one replaced
  std::mutex mutex;  // guards results and retained_items; results are never erased while bound
  std::unordered_map<std::string, LayoutResult> results;
  std::size_t retained_items{};
};
LayoutEvaluationCache* bound_layout_evaluation(const Document& document) noexcept {
  return document.layout_binding_.cache;
}
namespace {
double alignment(LayoutAlign a) { return static_cast<unsigned>(a) * .5; }
bool dependent(LayoutSizing s) { return s == LayoutSizing::fill || s == LayoutSizing::percentage; }
double bounded(double v, double lo, double hi) { return std::clamp(v, lo, std::max(lo, hi)); }
struct Item {
  Uuid id;
  LayoutItemIntent intent;
  Rect frame;
  double width{}, height{};
  std::optional<LayoutIntent> nested{};
  bool resizable{}, top_left_frame{};
  friend bool operator==(const Item&, const Item&) = default;
};
struct AllocationCache {
  Uuid id;
  std::vector<Item> items;
  LayoutResult result;
};
// Values only: no document pointers, renderer state, or previous-frame fallbacks.
// Bounded independently on every evaluation worker (at most 8192 retained slots).
thread_local std::deque<AllocationCache> allocation_cache;
#include "layout_field_sampling.inc"
struct Solver {
  const Document& doc;
  std::vector<std::string> diagnostics;
  void warn(std::string text) {
    if (std::ranges::find(diagnostics, text) == diagnostics.end()) diagnostics.push_back(std::move(text));
  }
  LayoutSettings settings(const Uuid& id, std::optional<Point> provider, std::string* active = nullptr) {
    const auto* layout = layout_of(doc, id);
    if (!layout) return {};
    if (provider && provider->y > 0) for (const auto& v : layout->variants) {
      const auto aspect = provider->x / provider->y;
      if (v.enabled && provider->x >= v.min_width && provider->x < v.max_width &&
          aspect >= v.min_aspect && aspect < v.max_aspect) {
        if (active) *active = v.id;
        return v.settings;
      }
    }
    return layout->settings;
  }
  Rect measurement(const Uuid& id, unsigned depth) {
    if (depth > 128) { warn("Layout exceeds the 128-level measurement limit"); return {}; }
    const auto* object = doc.object_of(id);
    if (!object) return {};
    const auto& item = object->layout_item;
    if (layout_of(doc, id)) {
      auto s = settings(id, {});
      // Intrinsic measurement supplies a basis, not the later allocated slot.
      // Dependent dimensions are resolved with that slot during placement.
      if (dependent(s.width_policy)) s.width_policy = LayoutSizing::fixed;
      if (dependent(s.height_policy)) s.height_policy = LayoutSizing::fixed;
      const auto size = dimensions(id, s, {}, depth + 1);
      return {0, 0, size.x, size.y};
    }
    const auto source = layout_content_source(doc, id);
    const bool captured_content = !doc.find_primitive(source) &&
        !doc.find_path(source) && !doc.raster.find_image(source);
    if ((item.stored_frame || captured_content) && item.initialized)
      return {item.frame_x, item.frame_y, item.frame_width, item.frame_height};
    return layout_intrinsic_frame(doc, source);
  }
  double dimension(LayoutSizing policy, double fixed, double percent, double intrinsic,
                   std::optional<double> provider, double lo, double hi) {
    double result = fixed;
    if (policy == LayoutSizing::hug) result = intrinsic;
    if (dependent(policy)) {
      if (provider) result = *provider * (policy == LayoutSizing::percentage ? percent / 100 : 1);
      else warn("Fill/Percentage has no definite containing dimension; using Fixed dimension");
    }
    if (lo > hi) warn("Minimum size exceeds maximum size; minimum takes precedence");
    return bounded(result, lo, hi);
  }
  std::vector<Item> items(const Uuid& id, unsigned depth) {
    std::vector<Item> result;
    if (const auto* children = doc.children_of(id)) for (const auto& child : *children) {
      const auto* object = doc.object_of(child);
      if (!object || doc.find_field(child) || doc.masks.find(child) || !object->layout_item.managed) continue;
      auto intent = object->layout_item;
      const auto frame = measurement(child, depth + 1);
      if (!intent.initialized) { intent.width = frame.width; intent.height = frame.height; }
      result.push_back({child, intent, frame});
    }
    return result;
  }
  Point dimensions(const Uuid& id, const LayoutSettings& s, std::optional<Point> provider, unsigned depth,
                   const std::vector<Item>* sampled_items = nullptr) {
    Point natural{s.width, s.height};
    if (s.width_policy == LayoutSizing::hug || s.height_policy == LayoutSizing::hug) {
      auto children = sampled_items ? *sampled_items : items(id, depth);
      const bool definite_columns = s.column_sizing != LayoutTrackSizing::automatic && (s.mode == LayoutMode::row || s.mode == LayoutMode::grid);
      const bool definite_rows = s.row_sizing != LayoutTrackSizing::automatic && (s.mode == LayoutMode::column || s.mode == LayoutMode::grid);
      double sum_w{}, sum_h{}, max_w{}, max_h{};
      for (const auto& child : children) {
        const auto& c = child.intent;
        if ((s.width_policy == LayoutSizing::hug && !definite_columns && dependent(c.width_policy)) ||
            (s.height_policy == LayoutSizing::hug && !definite_rows && dependent(c.height_policy)))
          warn("Cyclic sizing: a Hug axis cannot contain Fill/Percentage items on that axis");
        const auto w = bounded(c.width_policy == LayoutSizing::hug ? child.frame.width : c.width, c.min_width, c.max_width);
        const auto h = bounded(c.height_policy == LayoutSizing::hug ? child.frame.height : c.height, c.min_height, c.max_height);
        sum_w += w; sum_h += h; max_w = std::max(max_w, w); max_h = std::max(max_h, h);
      }
      const auto n = children.size();
      const auto gaps = n ? static_cast<double>(n - 1) * s.gap : 0;
      natural = {max_w, max_h};
      if (s.mode == LayoutMode::row || s.mode == LayoutMode::wrap) natural.x = sum_w + gaps;
      if (s.mode == LayoutMode::column) natural.y = sum_h + gaps;
      if (s.mode == LayoutMode::grid && n) {
        const auto cols = std::min(n, static_cast<std::size_t>(s.columns));
        const auto rows = (n + cols - 1) / cols;
        natural = {cols * max_w + (cols - 1) * s.gap, rows * max_h + (rows - 1) * s.line_gap};
      }
      const auto fixed_extent = [](std::size_t count, const auto& tracks, double gap) {
        const auto sizes = track_sizes(count, LayoutTrackSizing::fixed, tracks, 0, gap);
        return std::accumulate(sizes.begin(), sizes.end(), count ? (count - 1) * gap : 0.0);
      };
      const auto columns = s.mode == LayoutMode::grid ? std::min(n, static_cast<std::size_t>(s.columns)) : n;
      const auto rows = s.mode == LayoutMode::grid && columns ? (n + columns - 1) / columns : n;
      if ((s.mode == LayoutMode::row || s.mode == LayoutMode::grid) && s.column_sizing == LayoutTrackSizing::fixed)
        natural.x = fixed_extent(columns, s.column_tracks, s.gap);
      if ((s.mode == LayoutMode::column || s.mode == LayoutMode::grid) && s.row_sizing == LayoutTrackSizing::fixed)
        natural.y = fixed_extent(rows, s.row_tracks, s.mode == LayoutMode::grid ? s.line_gap : s.gap);
      if (s.mode == LayoutMode::wrap && s.height_policy == LayoutSizing::hug && s.width_policy != LayoutSizing::hug) {
        const auto width = dimension(s.width_policy, s.width, s.width_percent, natural.x, provider ? std::optional{provider->x} : std::nullopt, s.min_width, s.max_width);
        const auto available = std::max(0.0, width - s.padding_left - s.padding_right);
        double x{}, line{}, height{};
        bool started = false;
        for (const auto& child : children) {
          const auto& c = child.intent;
          const auto w = c.width_policy == LayoutSizing::fill
              ? bounded(c.width, c.min_width, c.max_width)
              : dimension(c.width_policy, c.width, c.width_percent, child.frame.width,
                          available, c.min_width, c.max_width);
          const auto h = bounded(c.height_policy == LayoutSizing::hug ? child.frame.height : c.height,
                                 c.min_height, c.max_height);
          if (started && x + s.gap + w > available) { height += line + s.line_gap; x = 0; line = 0; started = false; }
          x += (started ? s.gap : 0) + w; line = std::max(line, h); started = true;
        }
        natural.y = height + line;
      }
      natural.x += s.padding_left + s.padding_right; natural.y += s.padding_top + s.padding_bottom;
    }
    const bool balanced_width = s.width_policy == LayoutSizing::hug && s.column_sizing == LayoutTrackSizing::balanced &&
        (s.mode == LayoutMode::row || s.mode == LayoutMode::grid);
    const bool balanced_height = s.height_policy == LayoutSizing::hug && s.row_sizing == LayoutTrackSizing::balanced &&
        (s.mode == LayoutMode::column || s.mode == LayoutMode::grid);
    if (balanced_width || balanced_height) warn("Balanced tracks need a definite container size; using the Custom dimension on Fit Children axes");
    return {dimension(balanced_width ? LayoutSizing::fixed : s.width_policy, s.width, s.width_percent, natural.x,
                      provider ? std::optional{provider->x} : std::nullopt, s.min_width, s.max_width),
            dimension(balanced_height ? LayoutSizing::fixed : s.height_policy, s.height, s.height_percent, natural.y,
                      provider ? std::optional{provider->y} : std::nullopt, s.min_height, s.max_height)};
  }
  void distribute(std::span<Item> children, bool vertical, double available, double gap) {
    double fixed = children.empty() ? 0 : (children.size() - 1) * gap;
    std::vector<Item*> fill;
    for (auto& item : children) {
      if ((vertical ? item.intent.height_policy : item.intent.width_policy) == LayoutSizing::fill) fill.push_back(&item);
      else fixed += vertical ? item.height : item.width;
    }
    if (fill.empty()) return;
    const auto remaining = std::max(0.0, available - fixed);
    double lo = 0, hi = 1000000;
    // Bounded water filling, independent of ordering and previous evaluation.
    for (unsigned iteration = 0; iteration < 48; ++iteration) {
      const auto share = (lo + hi) / 2;
      double sum{};
      for (const auto* item : fill) sum += vertical
          ? bounded(share, item->intent.min_height, item->intent.max_height)
          : bounded(share, item->intent.min_width, item->intent.max_width);
      if (sum > remaining) hi = share; else lo = share;
    }
    for (auto* item : fill) {
      if (vertical) item->height = bounded(lo, item->intent.min_height, item->intent.max_height);
      else item->width = bounded(lo, item->intent.min_width, item->intent.max_width);
    }
  }
  LayoutResult build(const Uuid& id, std::optional<Point> provider) {
    LayoutResult result;
    auto s = settings(id, provider, &result.active_variant);
    const LayoutFields fields(doc, id);
    auto children = items(id, 0);
    fields.settings(s); fields.tracks(s, children.size());
    for (std::size_t i = 0; i < children.size(); ++i) fields.item(children[i], i, children.size());
    result.settings = s;
    const auto size = dimensions(id, s, provider, 0, &children);
    result.frame = {0, 0, size.x, size.y};
    if (const auto* object = doc.object_of(id); object && object->parent && provider &&
        layout_of(doc,*object->parent) && object->layout_item.content == LayoutContent::resize_frame && object->layout_item.managed)
      result.frame = {0, 0, provider->x, provider->y};
    result.content_frame = {s.padding_left, s.padding_top, std::max(0.0, result.frame.width - s.padding_left - s.padding_right),
                           std::max(0.0, result.frame.height - s.padding_top - s.padding_bottom)};
    if (!doc.enabled_of(id).value_or(false)) return result;
    const auto inner = result.content_frame;
    for (std::size_t i = 0; i < children.size(); ++i) {
      auto& item = children[i];
      auto& c = item.intent;
      if (const auto* nested = layout_of(doc, item.id)) item.nested = *nested;
      item.resizable = layout_resize_supported(doc, item.id);
      item.top_left_frame = doc.find_text(layout_content_source(doc, item.id)) || item.nested.has_value();
      const bool column_tracks = s.column_sizing != LayoutTrackSizing::automatic && (s.mode == LayoutMode::row || s.mode == LayoutMode::grid);
      const bool row_tracks = s.row_sizing != LayoutTrackSizing::automatic && (s.mode == LayoutMode::column || s.mode == LayoutMode::grid);
      if (s.width_policy == LayoutSizing::hug && !column_tracks && dependent(c.width_policy)) c.width_policy = LayoutSizing::fixed;
      if (s.height_policy == LayoutSizing::hug && !row_tracks && dependent(c.height_policy)) c.height_policy = LayoutSizing::fixed;
      item.width = dimension(c.width_policy, c.width, c.width_percent, item.frame.width, inner.width, c.min_width, c.max_width);
      item.height = dimension(c.height_policy, c.height, c.height_percent, item.frame.height, inner.height, c.min_height, c.max_height);
    }
    for (auto& item : children) if (layout_of(doc, item.id)) {
      const Point slot{item.width,item.height};
      const auto nested = settings(item.id, slot);
      const auto measured = dimensions(item.id, nested, slot, 0);
      item.frame = {0,0,measured.x,measured.y};
    }
    for (const auto& cached : allocation_cache)
      if (cached.id == id && cached.items == children && cached.result.frame == result.frame &&
          cached.result.settings == s && cached.result.active_variant == result.active_variant) {
        auto reused = cached.result;
        for (const auto& diagnostic : diagnostics)
          if (std::ranges::find(reused.diagnostics, diagnostic) == reused.diagnostics.end()) reused.diagnostics.push_back(diagnostic);
        return reused;
      }
    const auto cache_items = children;
    const auto emit = [&](Item& item, Rect slot) {
      if (layout_of(doc, item.id)) {
        const auto nested = settings(item.id, Point{slot.width, slot.height});
        const auto measured = dimensions(item.id, nested, Point{slot.width, slot.height}, 0);
        item.frame = {0, 0, measured.x, measured.y};
      }
      const auto& c = item.intent;
      double sx = 1, sy = 1;
      auto frame = item.frame;
      if (c.content == LayoutContent::resize_frame || (c.content == LayoutContent::fill && item.resizable && !item.nested)) {
        if (item.resizable) {
          if (item.top_left_frame) frame = {0, 0, slot.width, slot.height};
          else frame = {-slot.width/2, -slot.height/2, slot.width, slot.height};
        } else warn("Resize Frame is unavailable for an item; keeping its authored size");
      } else if (c.content != LayoutContent::keep_size) {
        if (frame.width <= 0 || frame.height <= 0) warn("Cannot fit an empty measurement frame");
        else {
          sx = slot.width / frame.width; sy = slot.height / frame.height;
          if (c.content == LayoutContent::fit) sx = sy = std::min(sx, sy);
          if (c.content == LayoutContent::cover) sx = sy = std::max(sx, sy);
        }
      }
      const auto x = slot.x + alignment(c.anchor_x) * (slot.width - sx * frame.width) - sx * frame.x;
      const auto y = slot.y + alignment(c.anchor_y) * (slot.height - sy * frame.height) - sy * frame.y;
      result.item_indices.emplace(item.id.text(), result.items.size());
      result.items.push_back({item.id, item.frame, slot, {sx, 0, 0, sy, x, y}, c.content});
      if (slot.x < inner.x - 1e-6 || slot.y < inner.y - 1e-6 || slot.x + slot.width > inner.x + inner.width + 1e-6 || slot.y + slot.height > inner.y + inner.height + 1e-6)
        warn("Layout items overflow the available frame");
    };
    const auto flow = [&](std::span<Item> line, bool vertical, Rect region) {
      const auto main = vertical ? region.height : region.width;
      distribute(line, vertical, main, s.gap);
      double used = line.empty() ? 0 : (line.size() - 1) * s.gap;
      for (const auto& item : line) used += vertical ? item.height : item.width;
      double cursor = (vertical ? region.y : region.x) + alignment(s.main_align) * (main - used);
      for (auto& item : line) {
        Rect slot = vertical ? Rect{region.x + alignment(s.cross_align) * (region.width - item.width), cursor, item.width, item.height}
                             : Rect{cursor, region.y + alignment(s.cross_align) * (region.height - item.height), item.width, item.height};
        emit(item, slot); cursor += (vertical ? item.height : item.width) + s.gap;
      }
    };
    const bool custom_row = s.mode == LayoutMode::column && s.row_sizing != LayoutTrackSizing::automatic;
    const bool custom_column = s.mode == LayoutMode::row && s.column_sizing != LayoutTrackSizing::automatic;
    if ((s.mode == LayoutMode::row || s.mode == LayoutMode::column) && !custom_row && !custom_column)
      flow(children, s.mode == LayoutMode::column, inner);
    else if (s.mode == LayoutMode::anchored) for (auto& item : children)
      emit(item, {inner.x + alignment(item.intent.anchor_x) * (inner.width - item.width),
                  inner.y + alignment(item.intent.anchor_y) * (inner.height - item.height), item.width, item.height});
    else if ((s.mode == LayoutMode::grid || custom_row || custom_column) && !children.empty()) {
      const auto cols = custom_row ? 1 : custom_column ? children.size() : std::min(children.size(), static_cast<std::size_t>(s.columns));
      const auto rows = (children.size() + cols - 1) / cols;
      const auto row_gap = custom_row ? s.gap : s.line_gap;
      const auto widths = track_sizes(cols, custom_row ? LayoutTrackSizing::automatic : s.column_sizing, s.column_tracks, inner.width, s.gap);
      const auto heights = track_sizes(rows, custom_column ? LayoutTrackSizing::automatic : s.row_sizing, s.row_tracks, inner.height, row_gap);
      const auto align_x = custom_row ? s.cross_align : s.main_align;
      const auto align_y = custom_row ? s.main_align : s.cross_align;
      const auto used_width = std::accumulate(widths.begin(), widths.end(), (cols - 1) * s.gap);
      const auto used_height = std::accumulate(heights.begin(), heights.end(), (rows - 1) * row_gap);
      std::vector<double> xs(cols, inner.x + alignment(align_x) * (inner.width - used_width));
      std::vector<double> ys(rows, inner.y + alignment(align_y) * (inner.height - used_height));
      for (std::size_t i = 1; i < cols; ++i) xs[i] = xs[i-1] + widths[i-1] + s.gap;
      for (std::size_t i = 1; i < rows; ++i) ys[i] = ys[i-1] + heights[i-1] + row_gap;
      for (std::size_t i = 0; i < children.size(); ++i) {
        auto& item = children[i]; const auto& c = item.intent;
        const auto cw = widths[i % cols], ch = heights[i / cols];
        item.width = dimension(c.width_policy, c.width, c.width_percent, item.frame.width, cw, c.min_width, c.max_width);
        item.height = dimension(c.height_policy, c.height, c.height_percent, item.frame.height, ch, c.min_height, c.max_height);
        emit(item, {xs[i % cols] + alignment(align_x) * (cw - item.width),
                    ys[i / cols] + alignment(align_y) * (ch - item.height), item.width, item.height});
      }
    } else if (s.mode == LayoutMode::wrap) {
      std::size_t begin{}; double y = inner.y;
      while (begin < children.size()) {
        std::size_t end = begin; double width{}, height{};
        while (end < children.size()) {
          const auto& item = children[end];
          const double w = item.intent.width_policy == LayoutSizing::fill
              ? bounded(item.intent.width, item.intent.min_width, item.intent.max_width) : item.width;
          if (end != begin && width + s.gap + w > inner.width) break;
          const double h = item.intent.height_policy == LayoutSizing::fill
              ? bounded(item.intent.height, item.intent.min_height, item.intent.max_height) : item.height;
          width += (end == begin ? 0 : s.gap) + w; height = std::max(height, h); ++end;
        }
        for (auto i = begin; i < end; ++i) if (children[i].intent.height_policy == LayoutSizing::fill)
          children[i].height = bounded(height, children[i].intent.min_height, children[i].intent.max_height);
        flow(std::span{children}.subspan(begin, end - begin), false, {inner.x, y, inner.width, height});
        y += height + s.line_gap; begin = end;
      }
    }
    result.diagnostics = diagnostics;
    std::erase_if(allocation_cache, [&](const auto& entry) { return entry.id == id; });
    if (cache_items.size() <= 8192) {
      allocation_cache.push_front({id,cache_items,result});
      std::size_t retained{};
      for (const auto& entry : allocation_cache) retained += entry.items.size();
      while (allocation_cache.size() > 128 || retained > 8192) {
        retained -= allocation_cache.back().items.size(); allocation_cache.pop_back();
      }
    }
    return result;
  }
};
LayoutResult solve_layout(const Document& doc, const Uuid& id) {
  if (!layout_of(doc, id)) return {};
  std::vector<Uuid> chain{id};
  auto parent = doc.parent_of(id);
  while (parent && layout_of(doc, *parent) && chain.size() < 128) {
    chain.push_back(*parent); parent = doc.parent_of(*parent);
  }
  std::optional<Point> provider;
  if (!parent) if (const auto* board = doc.owning_artboard(chain.back())) provider = Point{board->width, board->height};
  Solver solver{doc, {}};
  LayoutResult result;
  for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
    if (it != chain.rbegin()) {
      const auto* slot = result.item(*it);
      provider = slot ? std::optional{Point{slot->slot.width, slot->slot.height}} : std::nullopt;
    }
    result = solver.build(*it, provider);
  }
  return result;
}
const LayoutResult& evaluation_result(const Document& doc, const Uuid& id, LayoutResult& fallback) {
  auto* cache = bound_layout_evaluation(doc);
  if (!cache) return fallback = solve_layout(doc, id);
  {
    const std::scoped_lock lock(cache->mutex);
    if (const auto found = cache->results.find(id.text()); found != cache->results.end()) return found->second;
  }
  // Solve unlocked: a layout may query others. Concurrent solves of one layout agree.
  fallback = solve_layout(doc, id);
  const std::scoped_lock lock(cache->mutex);
  if (const auto found = cache->results.find(id.text()); found != cache->results.end()) return found->second;
  if (cache->results.size() < 128 && cache->retained_items + fallback.items.size() <= 8192) {
    cache->retained_items += fallback.items.size();
    return cache->results.emplace(id.text(), std::move(fallback)).first->second;
  }
  return fallback;
}
} // namespace

LayoutEvaluationScope::LayoutEvaluationScope(const Document& doc) : LayoutEvaluationScope(doc, EvalContext{}) {}
LayoutEvaluationScope::LayoutEvaluationScope(const Document& doc, const EvalContext& fields, bool layout_fields)
    : document_(doc), cache_(std::make_unique<LayoutEvaluationCache>()) {
  cache_->fields = fields;
  cache_->layout_fields = layout_fields;
  cache_->previous = std::exchange(doc.layout_binding_.cache, cache_.get());
}
LayoutEvaluationScope::~LayoutEvaluationScope() { document_.layout_binding_.cache = cache_->previous; }

LayoutResult evaluate_layout(const Document& doc, const Uuid& id) {
  LayoutResult fallback;
  return evaluation_result(doc, id, fallback);
}

AffineTransform layout_input_matrix(const Document& doc, const Uuid& id) {
  if (!layout_managed(doc, id)) return {};
  LayoutResult fallback;
  const auto& result = evaluation_result(doc, *doc.parent_of(id), fallback);
  const auto* slot = result.item(id);
  return slot ? slot->input : AffineTransform{};
}

std::optional<Rect> layout_assigned_frame(const Document& doc, const Uuid& id) {
  auto owner = id;
  for (unsigned depth = 0; depth < 128 && !layout_managed(doc, owner); ++depth) {
    const auto parent = doc.parent_of(owner);
    if (!parent || layout_content_source(doc, *parent) != layout_content_source(doc, owner)) return {};
    owner = *parent;
  }
  if (!layout_managed(doc, owner)) return {};
  const auto* object = doc.object_of(owner);
  const auto content = object->layout_item.content;
  if ((content != LayoutContent::resize_frame && content != LayoutContent::fill) ||
      !layout_resize_supported(doc, owner) || (content == LayoutContent::fill && layout_of(doc, owner))) return {};
  LayoutResult fallback;
  const auto& result = evaluation_result(doc, *object->parent, fallback);
  const auto* slot = result.item(owner);
  return slot ? std::optional{slot->slot} : std::nullopt;
}
} // namespace vecto::core
