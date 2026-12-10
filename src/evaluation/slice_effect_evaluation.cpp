#include "slice_effect_evaluation.hpp"
#include "slice_region_geometry.hpp"
#include "effector_field_evaluator.hpp"
#include "curve_reference.hpp"
#include "vecto/core/effect_fields.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <numeric>
#include <numbers>

namespace vecto::core {
void bind_slice_effects(const EvalContext& eval, const Document& document, std::vector<EvaluatedStyleProgram>& styles,
    Rect bounds, AffineTransform owner_inverse) {
  for (auto& style:styles) for (auto& effect:style.effects) {
    if (effect.type!=EffectType::slice) continue;
    effect.slices={}; effect.warning.reset();
    if (!effect.enabled || !has_effect_opacity(effect)) continue;
    std::optional<CanonicalPath> source;
    std::vector<PatternGridCell> cells;
    if (effect.slice.mode==SliceMode::custom && effect.slice_source) {
      const auto id=*effect.slice_source;
      if (const auto* p=document.find_primitive(id)) {
        if (p->kind==PrimitiveKind::pattern_grid) {
          // Consume generated cells, independent of their display style. A union
          // of the full pattern loses every shared boundary when gaps are zero.
          auto grid=*p; grid.pattern_grid.output=PatternGridOutput::cells;
          source=make_pattern_grid_path(grid,&cells);
        }
      }
      if (source) source=*transform_canonical_path(std::make_shared<const CanonicalPath>(std::move(*source)),
          compose(owner_inverse,document.world_matrix(id).value_or(AffineTransform{})));
      else if (const auto path=evaluated_curve_reference(eval,document,id,owner_inverse)) source=*path;
    }
    FieldStackSampler sampler;
    if (const auto* entries=document.effects.effect_entries(style.definition, effect.effect))
      for (const auto& intent:*entries) if (intent.id==effect.effect && !intent.fields.empty())
        sampler=prepare_field_stack_sampler(eval,document,owner_inverse,intent.fields);
    const auto size_weights=[&](bool columns) {
      auto weights=slice_grid_weights(effect.slice,columns);
      for (std::uint32_t i=0;i<weights.size();++i) {
        // Sample the undisplaced band centers: size changes must not feed back
        // into the Field that defines the layout.
        const double u=(i+.5)/weights.size();
        const Point anchor{bounds.x+bounds.width*(columns?u:.5),bounds.y+bounds.height*(columns?.5:u)};
        const auto value=sampler.evaluate(weights[i],anchor,i,{}, {i,std::uint32_t(weights.size())},
            columns?"slice.column_size":"slice.row_size");
        const double weight=std::clamp(1+(value.value-1)*value.mask_weight(),.001,100.);
        weights[i]=1+(weight-1)*effect.slice.strength;
      }
      return weights;
    };
    std::vector<double> columns,rows;
    if (effect.slice.mode==SliceMode::grid) {columns=size_weights(true);rows=size_weights(false);}
    effect.slices.regions=make_slice_regions(effect.slice,bounds,source,effect.warning,cells,columns,rows);
    const auto& regions=*effect.slices.regions;
    std::vector<std::uint32_t> permutation(regions.size()); std::iota(permutation.begin(),permutation.end(),0);
    if (effect.slice.mode==SliceMode::grid && effect.slice.shuffle)
      for (std::size_t i=permutation.size();i>1;--i) {
        const auto j=std::size_t(slice_random(std::uint32_t(i),effect.slice.seed,50)*i);
        std::swap(permutation[i-1],permutation[j]);
      }
    for (std::uint32_t i=0;i<regions.size();++i) {
      auto s=effect.slice; const auto& region=regions[i];
      const auto random=[&](std::uint32_t channel) {return 2*slice_random(region.id,s.seed,channel)-1;};
      s.position_x+=s.random_position_x*random(1); s.position_y+=s.random_position_y*random(2);
      s.scale_x*=1+s.random_scale_x*random(3); s.scale_y*=1+s.random_scale_y*random(4);
      s.rotation+=s.random_rotation*random(5); s.opacity+=s.random_opacity*random(6);
      s.hue+=s.random_hue*random(7); s.saturation*=1+s.random_saturation*random(8); s.value*=1+s.random_value*random(9);
      s.hue=std::remainder(s.hue,360.);
      // Apply Fields to the randomized value, so a zero Mask is truly neutral.
      for (const auto& target:slice_field_channels) sampler.bind_vector_component(target.property,s.*target.member);
      for (const auto& target:slice_field_channels) {
        const auto value=sampler.evaluate(s.*target.member,region.centroid,region.id,{}, {i,std::uint32_t(regions.size())},target.property);
        const double weighted=std::clamp(target.neutral+(value.value-target.neutral)*value.mask_weight(),target.minimum,target.maximum);
        s.*target.member=target.neutral+(weighted-target.neutral)*s.strength;
      }
      if (s.uniform_scale) s.scale_y=s.scale_x;
      const double angle=s.rotation*std::numbers::pi/180, c=std::cos(angle), sn=std::sin(angle);
      const auto& source_region=regions[permutation[i]];
      const Point source_center{std::lerp(region.centroid.x,source_region.centroid.x,s.strength),
          std::lerp(region.centroid.y,source_region.centroid.y,s.strength)};
      // Unequal shuffled tiles still cover their destination exactly once.
      double fit_x=1,fit_y=1;
      if (s.mode==SliceMode::grid && s.shuffle) {
        fit_x=std::lerp(1.,source_region.boundary.bounds.width/region.boundary.bounds.width,s.strength);
        fit_y=std::lerp(1.,source_region.boundary.bounds.height/region.boundary.bounds.height,s.strength);
      }
      AffineTransform transform{fit_x*c/s.scale_x,-fit_y*sn/s.scale_y,fit_x*sn/s.scale_x,fit_y*c/s.scale_y,0,0};
      const auto shifted=transform_point(transform,{region.centroid.x+s.position_x,region.centroid.y+s.position_y});
      transform.tx=source_center.x-shifted.x; transform.ty=source_center.y-shifted.y;
      AffineTransform window;
      if (s.edge==SliceEdge::free_pieces) {
        window={c*s.scale_x,sn*s.scale_x,-sn*s.scale_y,c*s.scale_y,0,0};
        const auto center=transform_point(window,region.centroid);
        window.tx=region.centroid.x+s.position_x-center.x;window.ty=region.centroid.y+s.position_y-center.y;
        effect.slices.output_bounds=united(effect.slices.output_bounds,transformed_bounds(region.boundary.bounds,window));
      }
      effect.slices.samples.push_back({transform,s.opacity,s.hue,s.saturation,s.value,window});
    }
  }
}
} // namespace vecto::core
