#pragma once

#include "vecto/core/evaluator.hpp"
#include "deformer_field_parameters.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace vecto::core {

// Component masks are binary at authored/generated endpoints. Interpolating
// their displacement along a segment preserves connected curve geometry.
class PathFieldInfluence final {
 public:
  PathFieldInfluence(const BendEvaluationContext& context, const CanonicalPath& path, const BendIntent* intent = nullptr)
      : context_(context), path_(path), intent_(intent) {}
  void element(std::size_t index) {
    if (path_.elements[index].verb == PathVerb::move) contour_ = index;
    start_ = index == contour_ ? index : index - 1;
    end_ = path_.elements[index].verb == PathVerb::close ? contour_ : index;
  }
  double amount(Point point, double t = 1.0) const {
    if (context_.field_value && intent_) {
      const auto value = sampled(point, t);
      return deformer_field_parameter(*intent_)
          ? std::clamp(value.mask, 0.0, 1.0) : value.weighted();
    }
    if (context_.component_influence)
      return std::clamp(std::lerp(context_.component_influence(point, path_, start_),
          context_.component_influence(point, path_, end_), t), 0.0, 1.0);
    return context_.influence ? std::clamp(context_.influence(point), 0.0, 1.0) : 1.0;
  }
  double value(Point point, double t = 1.0) const { return sampled(point, t).value; }
  std::pair<double,double> value_and_amount(Point point, double t = 1.0) const {
    if (context_.field_value && intent_) {
      const auto value = sampled(point, t);
      return {value.value, deformer_field_parameter(*intent_)
          ? std::clamp(value.mask, 0.0, 1.0) : value.weighted()};
    }
    return {value(point,t),amount(point,t)};
  }
  void parameters(BendIntent& out, Point point, double t = 1.0) const {
    if (intent_) apply_deformer_parameter_fields(out, *intent_, context_, point, &path_, start_, end_, t);
  }
  double parameter(std::string_view property, double base, double neutral, Point point, double t = 1.0) const {
    return deformer_parameter_field_value(context_, property, base, neutral, point, &path_, start_, end_, t);
  }
 private:
  FieldLayerResult sampled(Point point, double t) const {
    const double base = intent_ ? deformer_field_base(*intent_) : 1.0;
    if (!context_.field_value) return {base};
    const auto start = context_.field_value(point, &path_, start_, base);
    const auto end = start_ == end_ || !context_.field_depends_on_components ? start :
        context_.field_value(point, &path_, end_, base);
    return {std::lerp(start.value, end.value, t), std::lerp(start.mask, end.mask, t)};
  }
  const BendEvaluationContext& context_;
  const CanonicalPath& path_;
  const BendIntent* intent_{};
  std::size_t contour_{}, start_{}, end_{};
};

}  // namespace vecto::core
