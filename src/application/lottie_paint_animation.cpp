#include "lottie_internal.hpp"
#include "vecto/core/appearance_compositing_animation.hpp"
#include "vecto/core/material_animation.hpp"
#include "vecto/core/stroke_animation.hpp"
#include <stdexcept>

namespace vecto::application::lottie_detail {
namespace {
const GradientStop* stop_target(const AppearanceEntry& entry,const AnimationTrack& track) {
  for(const auto& stop:entry.material.stops)
    if(track.property==gradient_stop_animation_property(entry.id,stop.id,"color") ||
        track.property==gradient_stop_animation_property(entry.id,stop.id,"offset"))return &stop;
  return nullptr;
}
const AppearanceEntry* target(const Document& document,const AnimationTrack& track) {
  auto property=std::string_view(track.property);
  if(const auto* entry=appearance_compositing_target(document,track.owner,property))
    return property=="opacity"?entry:nullptr;
  if(const auto* entry=stroke_animation_target(document,track.owner,property))
    return property=="stroke_width"?entry:nullptr;
  if(material_animation_target(document,track.owner,property) &&
      (property.starts_with("mapping_transform.") || property=="mapping_space" || property=="extend" ||
        property=="interpolation" || property=="longest_hue_route")) {
    const auto* entries=document.appearance.appearance_entries({document.appearance.find_style_definition(track.owner)?
        AppearanceOwnerKind::style_definition:AppearanceOwnerKind::base,track.owner});
    if(entries)for(const auto& entry:*entries)
      if((entry.material.type==FillMaterialType::linear_gradient || entry.material.type==FillMaterialType::radial_gradient) &&
          track.property==material_animation_property(entry.id,property))return &entry;
  }
  const auto* entries=document.appearance.appearance_entries({document.appearance.find_style_definition(track.owner)?
      AppearanceOwnerKind::style_definition:AppearanceOwnerKind::base,track.owner});
  if(entries)for(const auto& entry:*entries)
    if(stop_target(entry,track) || property==appearance_color_animation_property(entry.id) ||
        (property==kBaseFillColor && entry.kind==AppearanceEntryKind::fill) ||
        (property==kBaseStrokeColor && entry.kind==AppearanceEntryKind::stroke))return &entry;
  return nullptr;
}
bool contributes(const Planner& plan,const AnimationTrack& track,const Uuid& owner) {
  if(!plan.dependencies.contains(owner.text()))return false;
  if(!plan.document.appearance.find_style_definition(track.owner))return true;
  const auto* appearance=plan.document.appearance.appearance_of(owner);
  return appearance && std::ranges::any_of(appearance->style_tags,[&](const auto& id) {
    const auto* tag=plan.document.appearance.find_style_tag(id);
    return tag && tag->enabled && tag->definition==track.owner;
  });
}
void describe_paint(Planner& plan,const Uuid& owner,const std::string& reason,bool native=false) {
  auto& row=plan.result.rows[plan.row(owner)];if(row.status==LottieStatus::blocked)return;
  if(!native || row.status!=LottieStatus::vector_conversion)
    row.status=native?LottieStatus::native:LottieStatus::vector_conversion;
  constexpr std::string_view static_paint="Static Lottie paths and solid paint.";
  if(row.reason.starts_with(static_paint))row.reason.replace(0,static_paint.size(),"Reusable vector geometry.");
  if(row.reason.find(reason)==std::string::npos)row.reason+=(row.reason.empty()?"":" ")+reason;
}
Color sample_paint(Planner& plan,const AnimatedPaint& paint,double frame,Color background,std::optional<double> backdrop,bool alpha=false) {
  auto color=paint.entry.color;double opacity=paint.entry.opacity;
  if(paint.color) {
    const auto sampled=sample_track(*paint.color,frame);
    if(!sampled || !std::holds_alternative<Color>(*sampled))throw std::runtime_error("Invalid animated paint color sample.");
    color=std::get<Color>(*sampled);
  }
  if(paint.opacity) {
    const auto sampled=sample_track(*paint.opacity,frame);
    if(!sampled || !std::holds_alternative<double>(*sampled))throw std::runtime_error("Invalid paint opacity sample.");
    opacity=std::clamp(std::get<double>(*sampled),0.,1.);
  }
  color=color_in_space(color,ColorSpace::linear_srgb);
  if(alpha) {color.alpha=1;return lottie_srgb(color,plan.result);} // True alpha: opacity is the keyed `o`.
  const double coverage=color.alpha*opacity*backdrop.value_or(1);
  if(backdrop) {
    color.red=std::lerp(background.red,color.red,coverage);
    color.green=std::lerp(background.green,color.green,coverage);
    color.blue=std::lerp(background.blue,color.blue,coverage);color.alpha=1;
  } else if(coverage!=1)throw std::runtime_error("Animated translucency requires a qualified opaque backdrop throughout the range.");
  // Explicit SDR output treatment matches the final image's channel clipping;
  // compositing occurs in extended linear color before this output conversion.
  return lottie_srgb(color,plan.result);
}
}
std::string paint_key(const Uuid& owner,const EvaluatedAppearanceEntry& entry) {
  return owner.text()+":"+entry.entry.text()+":"+(entry.tag?entry.tag->text():"");
}
void prepare_paint_animation(Planner& plan,OutputSnapshot& snapshot) {
  std::vector<AnimationSample> neutral;std::vector<Uuid> changed;
  for(const auto& track:plan.document.base_animation_tracks()) {
    check(plan.stop);if(!track.enabled || track.keys.empty())continue;
    if(plan.accepted_tracks.contains(track.id.text()))continue;
    const auto* entry=target(plan.document,track);
    if(!entry)continue;
    const auto* gradient_stop=stop_target(*entry,track);
    const bool gradient=entry->material.type==FillMaterialType::linear_gradient || entry->material.type==FillMaterialType::radial_gradient;
    // Spread and mapping-space Steps become timed gradient windows (LOTTIE-003).
    const bool hue_route=gradient && track.property==material_animation_property(entry->id,"longest_hue_route");
    const bool mode=hue_route || (gradient && (track.property==material_animation_property(entry->id,"extend") ||
        track.property==material_animation_property(entry->id,"mapping_space") ||
        track.property==material_animation_property(entry->id,"interpolation")));
    const bool mapping=mode || track.property.starts_with(material_animation_property(entry->id,"mapping_transform."));
    if(entry->material.type!=FillMaterialType::solid &&
        track.property!=stroke_animation_property(entry->id,"stroke_width") &&
        !(gradient && (mapping || gradient_stop || track.property==appearance_compositing_property(entry->id,"opacity"))))continue;
    if(gradient_stop && !gradient)continue;
    bool used{};
    for(const auto& owner:animation_affected_owners(plan.document,track.owner))if(contributes(plan,track,owner)) {
      used=true;changed.push_back(owner);
      if(plan.dependencies.at(owner.text()))plan.block(owner,"Animated paint feeding a consuming dependency needs an evaluated appearance converter.");
    }
    if(!used)continue;
    AnimationValue value=1.;
    if(track.value_type==AnimationValueType::color) { auto color=gradient_stop?gradient_stop->color:entry->color;color.alpha=1;value=color; }
    else if(gradient_stop)value=gradient_stop->offset;
    else if(mapping) {
      const auto sampled=sample_track(track,plan.result.source_start);
      if(!sampled || (hue_route?!std::holds_alternative<bool>(*sampled):mode?!std::holds_alternative<std::string>(*sampled):
          (!std::holds_alternative<double>(*sampled) || !std::isfinite(std::get<double>(*sampled))))) {
        for(const auto& owner:animation_affected_owners(plan.document,track.owner))
          if(contributes(plan,track,owner))plan.block(owner,"Invalid animated gradient mapping sample.");
        continue;
      }
      value=*sampled;
    }
    else if(track.property==stroke_animation_property(entry->id,"stroke_width")) {
      try {
        auto width=motion_property(plan,&track,entry->stroke_width);
        if(width.range.low<0 || !std::isfinite(width.range.low) || !std::isfinite(width.range.high))
          throw std::runtime_error("Animated stroke width needs a finite nonnegative curve envelope; zero-clamped excursions require bounded conversion.");
        // Evaluate one widest pose. Its visual bounds conservatively qualify
        // backdrops and fixed selection bounds over every emitted subframe.
        // A zero-width base/start must still retain its reusable source path.
        value=std::max(1.,width.range.high);plan.stroke_widths.emplace(track.id.text(),std::move(width));
      } catch(const std::exception& error) {
        check(plan.stop);
        for(const auto& owner:animation_affected_owners(plan.document,track.owner))
          if(contributes(plan,track,owner))plan.block(owner,error.what());
        continue;
      }
    }
    plan.paint_tracks.push_back(&track);plan.accepted_tracks.insert(track.id.text());
    (void)snapshot.document.set_animation_track_enabled(track.id,false);
    neutral.push_back({track.id,track.owner,track.property,std::move(value)});
  }
  if(!neutral.empty())apply_animation_samples(snapshot.document,neutral,snapshot.source_revision+1,changed);
}
void bind_paint_animation(Planner& plan,EvaluatedScene& scene) {
  for(auto& item:scene.items)for(auto& entry:item.appearance_program) {
    check(plan.stop);AnimatedPaint paint{item.owner,entry};
    const MotionProperty* width{};
    const auto owner=entry.tag?entry.definition:item.owner;
    for(const auto* track:plan.paint_tracks)if(track->owner==owner) {
      const auto* source=target(plan.document,*track);
      if(!source || source->id!=entry.entry)continue;
      if(const auto found=plan.stroke_widths.find(track->id.text());found!=plan.stroke_widths.end()) {
        width=&found->second;continue;
      }
      paint.entry.color=source->color;paint.entry.opacity=source->opacity;
      paint.entry.material=source->material;
      if(const auto* stop=stop_target(*source,*track))
        (track->value_type==AnimationValueType::color?paint.stops:paint.offsets).emplace_back(stop->id,track);
      else if(track->value_type==AnimationValueType::color)paint.color=track;
      else if(track->property==appearance_compositing_property(source->id,"opacity"))paint.opacity=track;
      else {
        auto field=std::string_view(track->property);
        if(material_animation_target(plan.document,track->owner,field)) {
          if(field=="extend")paint.extend=track;
          else if(field=="mapping_space")paint.space=track;
           else if(field=="interpolation")paint.interpolation=track;
           else if(field=="longest_hue_route")paint.longest_hue_route=track;
          else paint.mapping.emplace_back(field,track);
        }
      }
    }
    const bool modes=paint.extend || paint.space || paint.interpolation || paint.longest_hue_route;
    if(!paint.color && !paint.opacity && paint.stops.empty() && paint.offsets.empty() && paint.mapping.empty() && !modes && !width)continue;
    // Gradient Text fills paint the whole outline (as the renderer does); only
    // solid fills are split into colored Text runs.
    if(!item.modifiers.empty() || (!item.source.text().empty() && item.source!=item.owner) ||
        (entry.kind==AppearanceEntryKind::fill && !entry.tag && !gradient_material(entry) && item.text_paint_plan &&
         !item.text_paint_plan->batches.empty())) {
      plan.block(item.owner,"Animated paint on processed geometry or colored Text runs needs an appearance-aware converter.");continue;
    }
    if(width) {
      plan.paint_widths.emplace(paint_key(item.owner,entry),*width);
      const std::string reason=width->sampled?
          "Feature-aware procedural stroke width; reusable centered stroke and full-range bounds.":
          "Native animated stroke width; reusable centered stroke and full-range bounds.";
      describe_paint(plan,item.owner,reason,!width->sampled);
      if(entry.tag)describe_paint(plan,*entry.tag,reason,!width->sampled);
    }
    if(!paint.color && !paint.opacity && paint.stops.empty() && paint.offsets.empty() && paint.mapping.empty() && !modes)continue;
    plan.paint_sources.emplace(paint_key(item.owner,entry),paint);
    // Qualify the worst-case alpha, not a convenient opaque/empty playhead.
    // The existing converter records the backdrop recipe for later color samples.
    if(paint.opacity || std::ranges::any_of(paint.stops,[](const auto& stop) {
        return std::ranges::any_of(stop.second->keys,[](const auto& key){return std::get<Color>(key.value).alpha!=1;});
      }) || (paint.color && std::ranges::any_of(paint.color->keys,[](const auto& key) {
        return std::get<Color>(key.value).alpha!=1;
      })))entry.opacity=.5;
  }
}
void convert_paint_animation(Planner& plan,const EvaluatedScene& scene) {
  prepare_gradient_events(plan);
  const auto background=color_in_space(scene.artboard_color,ColorSpace::linear_srgb);
  for(const auto& [key,source]:plan.paint_sources) {
    check(plan.stop);
    if(gradient_material(source.entry))continue; // Spatial/temporal conversion shares one ramp layout at serialization.
    try {
      if(plan.alpha_paints.contains(key)) {
        // True Lottie alpha over a qualified backdrop: opaque color keys plus a keyed `o`.
        const double alpha=source.entry.color.alpha;
        if(source.color)for(const auto& k:source.color->keys)
          if(!std::holds_alternative<Color>(k.value) || std::abs(std::get<Color>(k.value).alpha-alpha)>1e-9)
            throw std::runtime_error("True Lottie alpha keys paint opacity; an animated color alpha is not qualified.");
        plan.paint_opacities.emplace(key,motion_property(plan,source.opacity,source.entry.opacity,100*alpha));
        if(source.color)plan.paint_colors.emplace(key,sampled_color_property(plan,{source.color},
            [&](double frame) {return sample_paint(plan,source,frame,background,std::nullopt,true);}));
        const std::string reason="True Lottie alpha: keyed paint opacity over the transparent or measured backdrop.";
        describe_paint(plan,source.owner,reason,true);if(source.entry.tag)describe_paint(plan,*source.entry.tag,reason,true);
        continue;
      }
      const auto it=plan.paint_backdrops.find(key);
      const auto backdrop=it==plan.paint_backdrops.end()?std::optional<double>{}:it->second;
      std::vector<const AnimationTrack*> tracks;
      if(source.color)tracks.push_back(source.color);
      if(source.opacity)tracks.push_back(source.opacity);
      auto property=sampled_color_property(plan,tracks,[&](double frame) { return sample_paint(plan,source,frame,background,backdrop); });
      plan.paint_colors.emplace(key,std::move(property));
      const std::string reason="Animated solid paint sampled to sRGB with SDR clipping; OKLab error <= "+number(plan.tolerances.temporal_color_oklab)+
          " and RGB error <= "+number(plan.tolerances.temporal_color_channel*255)+"/255 at probes.";
      describe_paint(plan,source.owner,reason);if(source.entry.tag)describe_paint(plan,*source.entry.tag,reason);
    } catch(const std::exception& error) { check(plan.stop);plan.block(source.owner,error.what()); }
  }
}
} // namespace vecto::application::lottie_detail
