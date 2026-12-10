struct EndpointPair final { std::size_t a{}, b{}; bool a_start{}, b_start{}; double gap{}; };
// Field-driven Bridge / Close Gaps: a pair joins only within the maximum read at
// its midpoint, and its connector uses the curvature read there.
struct BridgeFields final { PairField maximum, curvature; };
EndSite end_site(const Curve& curve, bool start) { return start ? curve.start_site : curve.end_site; }
bool within_field_maximum(const BridgeFields& fields, Point a, Point b, double gap, EndSite site_a, EndSite site_b) {
  return !fields.maximum || gap <= fields.maximum(lerp(a, b, .5), site_a, site_b);
}
bool bridgeable(const Curve& curve) { return !curve.closed && !curve.segments.empty(); }
bool finite_point(Point point) { return std::isfinite(point.x) && std::isfinite(point.y); }
std::optional<EndpointPair> closest_pair(const std::vector<Curve>& curves, bool allow_same,
                                         double maximum, const BridgeFields& fields) {
  std::optional<EndpointPair> best;
  for (std::size_t a = 0; a < curves.size(); ++a) {
    if (curves[a].closed || curves[a].segments.empty()) continue;
    for (std::size_t b = allow_same ? a : a + 1; b < curves.size(); ++b) {
      if (curves[b].closed || curves[b].segments.empty()) continue;
      for (bool a_start : {true, false}) for (bool b_start : {true, false}) {
        if (a == b && a_start == b_start) continue;
        const Point pa = a_start ? curves[a].start : end_point(curves[a]);
        const Point pb = b_start ? curves[b].start : end_point(curves[b]);
        const double gap = distance(pa, pb);
        if (fields.maximum && !(gap <= maximum && within_field_maximum(fields, pa, pb, gap,
            end_site(curves[a], a_start), end_site(curves[b], b_start)))) continue;
        if (!best || gap < best->gap) best = EndpointPair{a, b, a_start, b_start, gap};
      }
    }
  }
  return best;
}
// First minimum over the endpoint combinations of curves a and b in scan order.
std::optional<EndpointPair> closest_endpoints(const std::vector<Curve>& curves, std::size_t a, std::size_t b,
                                              double maximum = 0.0, const BridgeFields& fields = {}) {
  std::optional<EndpointPair> best;
  for (bool a_start : {true, false}) for (bool b_start : {true, false}) {
    if (a == b && a_start == b_start) continue;
    const Point pa = a_start ? curves[a].start : end_point(curves[a]);
    const Point pb = b_start ? curves[b].start : end_point(curves[b]);
    const double gap = distance(pa, pb);
    if (fields.maximum && !(gap <= maximum && within_field_maximum(fields, pa, pb, gap,
        end_site(curves[a], a_start), end_site(curves[b], b_start)))) continue;
    if (!best || gap < best->gap) best = EndpointPair{a, b, a_start, b_start, gap};
  }
  return best;
}

// Incremental equivalent of closest_pair over curve slots. A merge keeps the lower
// slot and retires the higher one, preserving the relative scan order of the
// erase-based loop. Each row caches its first minimum by (gap, b), so a merge only
// rescans rows whose cached pair touched the changed or retired slot. Requires
// NaN-free gaps (finite endpoints) so the per-row minima compose like the flat scan.
class BridgePairIndex final {
public:
  BridgePairIndex(const std::vector<Curve>& curves, bool allow_same, double maximum, const BridgeFields& fields)
      : curves_(curves), allow_same_(allow_same), maximum_(maximum), fields_(fields),
        alive_(curves.size(), true), rows_(curves.size()) {
    for (std::size_t a = 0; a < curves.size(); ++a) rebuild_row(a);
  }
  std::optional<EndpointPair> closest() const {
    std::optional<EndpointPair> best;
    for (const auto& row : rows_) if (row && (!best || row->gap < best->gap)) best = row;
    return best;
  }
  bool alive(std::size_t slot) const { return alive_[slot]; }
  // Slot `changed` was rewritten in place; `retired`, when set, no longer exists.
  void update(std::size_t changed, std::optional<std::size_t> retired) {
    if (retired) { alive_[*retired] = false; rows_[*retired].reset(); }
    rebuild_row(changed);
    const bool changed_open = bridgeable(curves_[changed]);
    for (std::size_t a = 0; a < rows_.size(); ++a) {
      if (a == changed || !alive_[a] || !bridgeable(curves_[a])) continue;
      auto& row = rows_[a];
      if (row && (row->b == changed || (retired && row->b == *retired))) { rebuild_row(a); continue; }
      if (a > changed || !changed_open) continue;
      const auto candidate = closest_endpoints(curves_, a, changed, maximum_, fields_);
      if (candidate && (!row || candidate->gap < row->gap || (candidate->gap == row->gap && changed < row->b)))
        row = candidate;
    }
  }

private:
  void rebuild_row(std::size_t a) {
    auto& row = rows_[a]; row.reset();
    if (!alive_[a] || !bridgeable(curves_[a])) return;
    for (std::size_t b = allow_same_ ? a : a + 1; b < curves_.size(); ++b) {
      if (!alive_[b] || !bridgeable(curves_[b])) continue;
      const auto candidate = closest_endpoints(curves_, a, b, maximum_, fields_);
      if (candidate && (!row || candidate->gap < row->gap)) row = candidate;
    }
  }
  const std::vector<Curve>& curves_;
  bool allow_same_{};
  double maximum_{};
  const BridgeFields& fields_;
  std::vector<bool> alive_;
  std::vector<std::optional<EndpointPair>> rows_;
};

// Joins the pair in place: a self pair closes curves[a]; otherwise the merged
// curve replaces curves[min(a, b)] and the caller removes max(a, b).
void join_pair(std::vector<Curve>& curves, const EndpointPair& pair, double curvature,
               bool close_gaps, bool smooth, bool preserve_sources) {
  if (pair.a == pair.b) {
    Curve source = pair.a_start ? reversed(curves[pair.a]) : curves[pair.a];
    auto joining = connector(source, source, 0.0, smooth);
    for (auto& segment : joining) segment.connection = true;
    source.segments.insert(source.segments.end(), joining.begin(), joining.end());
    source.closed = true; curves[pair.a] = std::move(source); return;
  }
  Curve first = pair.a_start ? reversed(curves[pair.a]) : curves[pair.a];
  Curve second = pair.b_start ? curves[pair.b] : reversed(curves[pair.b]);
  auto joining = connector(first, second, curvature, close_gaps ? smooth : true);
  for (auto& segment : joining) segment.connection = true;
  first.segments.insert(first.segments.end(), joining.begin(), joining.end());
  first.segments.insert(first.segments.end(), second.segments.begin(), second.segments.end());
  first.end_site = second.end_site;
  if (preserve_sources) {
    first.sources.insert(first.sources.end(), second.sources.begin(), second.sources.end());
    std::ranges::sort(first.sources);
    first.sources.erase(std::unique(first.sources.begin(), first.sources.end()), first.sources.end());
  }
  curves[std::min(pair.a, pair.b)] = std::move(first);
}

std::vector<Curve> bridge_curves(std::vector<Curve> curves, double maximum,
                                 double curvature, bool close_gaps, bool smooth, bool preserve_sources = false,
                                 const BridgeFields& fields = {}) {
  const auto pair_curvature = [&](const EndpointPair& pair) {
    if (!fields.curvature) return curvature;
    return fields.curvature(lerp(pair.a_start ? curves[pair.a].start : end_point(curves[pair.a]),
                                 pair.b_start ? curves[pair.b].start : end_point(curves[pair.b]), .5),
                            end_site(curves[pair.a], pair.a_start), end_site(curves[pair.b], pair.b_start));
  };
  if (curves.size() > 512) return {};
  if (preserve_sources) for (auto& curve : curves) curve.sources.push_back(curve.source);
  const bool finite = std::ranges::all_of(curves, [](const Curve& curve) {
    return finite_point(curve.start) && finite_point(end_point(curve)); });
  if (!finite) {
    // Non-finite endpoints can produce NaN gaps; keep the exhaustive scan.
    while (true) {
      const auto pair = closest_pair(curves, close_gaps, maximum, fields);
      if (!pair || pair->gap > maximum) break;
      join_pair(curves, *pair, pair_curvature(*pair), close_gaps, smooth, preserve_sources);
      if (pair->a != pair->b)
        curves.erase(curves.begin() + static_cast<std::ptrdiff_t>(std::max(pair->a, pair->b)));
    }
    return curves;
  }
  BridgePairIndex index(curves, close_gaps, maximum, fields);
  while (true) {
    const auto pair = index.closest();
    if (!pair || pair->gap > maximum) break;
    join_pair(curves, *pair, pair_curvature(*pair), close_gaps, smooth, preserve_sources);
    if (pair->a == pair->b) index.update(pair->a, std::nullopt);
    else index.update(std::min(pair->a, pair->b), std::max(pair->a, pair->b));
  }
  std::vector<Curve> output;
  for (std::size_t slot = 0; slot < curves.size(); ++slot)
    if (index.alive(slot)) output.push_back(std::move(curves[slot]));
  return output;
}
