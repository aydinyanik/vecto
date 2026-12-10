#include "vecto/core/spline_3d.hpp"
#include "animation_track_labels.hpp"
#include "vecto/core/motion_tracking.hpp"

namespace vecto::ui::windows {

QString noise_animation_field_label(const core::ScalarNoiseSettings& noise,std::string_view field) {
  if(field.starts_with("remap.point.")) {
    for(std::size_t i=0;i<noise.remap.size();++i) {
      const auto prefix=core::noise_profile_field(noise.remap[i].id,{});
      if(!field.starts_with(prefix)) continue;
      auto name=QString::fromStdString(std::string(field.substr(prefix.size())));
      name.replace('.',QStringLiteral(" · ")); if(!name.isEmpty()) name[0]=name[0].toUpper();
      return QStringLiteral("Remap · Point %1 · %2").arg(i+1).arg(name);
    }
    return QStringLiteral("Remap · Missing Point");
  }
  auto name=QString::fromStdString(std::string(field)); name.replace('_',' ');
  if(!name.isEmpty()) name[0]=name[0].toUpper(); return name;
}

QString component_track_label(const core::Document& document,const core::AnimationTrack& track) {
  if (track.property == core::kAnimationLayerWeight) return QStringLiteral("Weight");
  if (track.property == core::kAnimationLayerEnabled) return QStringLiteral("Enabled");
  if (track.property == core::kAnimationLayerBlend) return QStringLiteral("Mode");
  // Motion Tracker track channels: "<track name> · Attach X" / "· Enabled".
  if (const auto channel = core::tracking_channel_of_address(track.property)) {
    const auto* tracker = document.motion_tracking.find(track.owner);
    const auto* point = tracker ? tracker->points.find(channel->first) : nullptr;
    return (point ? QString::fromStdString(point->name) : QStringLiteral("Missing track")) +
        (channel->second == core::TrackingChannel::enabled ? QStringLiteral(" · Enabled") :
         channel->second == core::TrackingChannel::attach_y ? QStringLiteral(" · Attach Y") : QStringLiteral(" · Attach X"));
  }
  if (track.property.starts_with(core::kNodeGraphPrefix)) {
    if (const auto* owner = document.object_of(track.owner)) for (const auto& graph : owner->node_graphs) {
      const auto label = QString::fromStdString(graph.name);
      if (track.property == core::graph_enabled_property(graph.id)) return label + " · Enabled";
      for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
        if (track.property == core::graph_number_property(graph.id, graph.nodes[i].id))
          return label + QStringLiteral(" · Number %1 · Value").arg(i + 1);
        if (core::graph_has_input_values(graph.nodes[i].kind)) for (std::size_t port = 0; port < core::graph_node_type(graph.nodes[i].kind)->input_count; ++port)
          if (track.property == core::graph_input_property(graph.id, graph.nodes[i].id, port))
            return label + QStringLiteral(" · %1 %2 · %3").arg(QString::fromUtf8(core::graph_node_type(graph.nodes[i].kind)->label.data()))
                .arg(i + 1).arg(QString::fromUtf8(core::graph_input_label(graph.nodes[i].kind, port).data()));
        const auto prefix = core::graph_parameter_property(graph.id, graph.nodes[i].id, "");
        if (track.property.starts_with(prefix)) {
          auto field = QString::fromStdString(track.property.substr(prefix.size())); field.replace('_', ' '); field.replace('.', ' ');
          return label + QString(" · %1 %2 · %3").arg(QString::fromUtf8(core::graph_node_type(graph.nodes[i].kind)->label.data())).arg(i + 1).arg(field);
        }
      }
    }
    return QStringLiteral("Missing Graph Parameter");
  }
  if (const auto component = core::parse_color_component_property(track.property)) {
    core::AnimationTrack color;
    color.owner = track.owner; color.property = component->color_property;
    auto label = component_track_label(document, color);
    if (label.isEmpty()) {
      label = QString::fromStdString(color.property);
      label.replace('_', ' '); label.replace('.', QStringLiteral(" · "));
      if (!label.isEmpty()) label[0] = label[0].toUpper();
    }
    auto channel = QString::fromLatin1(core::color_component_name(component->component).data());
    channel[0] = channel[0].toUpper();
    return label + QStringLiteral(" · ") + (component->component == core::ColorAnimationComponent::alpha
        ? channel : QStringLiteral("OKLCH ") + channel);
  }
  if (track.property.starts_with(core::kPathPointAnimationPrefix)) {
    if (const auto* path = core::find_curve(document, track.owner)) {
      for (std::size_t c = 0; c < path->contours.size(); ++c) {
        const auto& contour = path->contours[c];
        for (std::size_t p = 0; p < contour.anchors.size(); ++p) {
          const auto prefix = core::path_point_animation_property(contour.anchors[p].id, {});
          if (!track.property.starts_with(prefix)) continue;
          auto field = QString::fromStdString(track.property.substr(prefix.size()));
          field.replace('_', ' '); field.replace('.', QStringLiteral(" · "));
          field[0] = field[0].toUpper();
          return QStringLiteral("Contour %1 · Point %2 · %3").arg(c + 1).arg(p + 1).arg(field);
        }
      }
    }
    return QStringLiteral("Missing Path Point");
  }
  // Rig Binding Bone influence: "<Bone> · Influence".
  if (track.property.starts_with(core::kRigBindingBonePrefix)) {
    if (const auto* bend = document.find_bend(track.owner))
      for (const auto& bone : bend->rig_binding.route)
        if (track.property == core::rig_binding_bone_influence_property(bone.bone))
          return QString::fromStdString(std::string(document.name_of(bone.bone))) + QStringLiteral(" · Influence");
    return QStringLiteral("Missing Bone · Influence");
  }
  if (track.property.starts_with(core::kTransformPrefix)) {
    if (const auto* transform = document.transform_of(track.owner)) {
      for (std::size_t i = 0; i < transform->prefixes.size(); ++i) {
        const auto prefix = core::transform_prefix_property(transform->prefixes[i].id, {});
        if (!track.property.starts_with(prefix)) continue;
        auto channel = QString::fromStdString(track.property.substr(prefix.size()));
        channel.replace('.', ' ');
        return QStringLiteral("Released Transform %1 %2").arg(i + 1).arg(channel);
      }
    }
    return QStringLiteral("Missing Released Transform");
  }
  if (track.property == core::kInstanceSource) return QStringLiteral("Instance · Reference (Step)");
  if(track.property.starts_with(core::kDeformerNoiseProfilePrefix)) {
    if(const auto* node=document.find_bend(track.owner)) for(std::size_t i=0;i<node->noise.remap.size();++i) {
      const auto prefix=core::deformer_noise_profile_property(node->noise.remap[i].id,{});
      if(!track.property.starts_with(prefix)) continue;
      auto name=QString::fromStdString(track.property.substr(prefix.size()));
      name.replace('.',QStringLiteral(" · ")); if(!name.isEmpty()) name[0]=name[0].toUpper();
      return QStringLiteral("Noise Remap · Point %1 · %2").arg(i+1).arg(name);
    }
    return QStringLiteral("Missing Noise Remap Point");
  }
  if(track.property.starts_with("particles3d.look_life.stop.")) {
    if(const auto* group=document.find_group(track.owner);group && group->particles_3d) {
      const auto& stops=group->particles_3d->look_color_life;
      for(std::size_t i=0;i<stops.size();++i) {
        const auto prefix=core::particle_look_stop_property(stops[i].id,{});
        if(!track.property.starts_with(prefix))continue;
        auto field=QString::fromStdString(track.property.substr(prefix.size()));field.replace('.',QStringLiteral(" · "));
        return QStringLiteral("Color over Life · Stop %1 · %2").arg(i+1).arg(field);
      }
    }
    return QStringLiteral("Color over Life · Missing Stop");
  }
  if(track.property.starts_with("particles3d.trail_gradient.stop.")) {
    if(const auto* group=document.find_group(track.owner);group && group->particles_3d) {
      const auto& stops=group->particles_3d->trail_gradient;
      for(std::size_t i=0;i<stops.size();++i) {
        const auto prefix=core::particle_trail_stop_property(stops[i].id,{});
        if(!track.property.starts_with(prefix))continue;
        auto field=QString::fromStdString(track.property.substr(prefix.size()));field.replace('.',QStringLiteral(" · "));
        return QStringLiteral("Color along Trail · Stop %1 · %2").arg(i+1).arg(field);
      }
    }
    return QStringLiteral("Color along Trail · Missing Stop");
  }
  if(track.property.starts_with("profile.")) {
    for(const auto name:core::kNodeProfileNames) if(const auto* points=core::node_profile(document,track.owner,name))
      for(std::size_t index=0;index<points->size();++index) {
        const auto prefix=core::node_profile_property(name,(*points)[index].id,{});
        if(!track.property.starts_with(prefix)) continue;
        auto label=QString::fromStdString(std::string(name)+" · Point "+std::to_string(index+1)+" · "+track.property.substr(prefix.size()));
        label.replace('-',' '); label.replace('.',QStringLiteral(" · "));
        if(!label.isEmpty()) label[0]=label[0].toUpper();
        return label;
      }
    return QStringLiteral("Missing Remap Point");
  }
  if (track.property.starts_with("effect.")) {
    const auto* definition=document.appearance.find_style_definition(track.owner);
    if (definition) for (const auto& effect : definition->effects) {
      const auto prefix="effect."+effect.id.text()+".";
      if (!track.property.starts_with(prefix)) continue;
      auto suffix=track.property.substr(prefix.size());
      if(effect.type==core::EffectType::noise_deform && suffix.starts_with("noise."))
        return QStringLiteral("Noise Deform · ")+noise_animation_field_label(effect.noise_deform_noise,std::string_view(suffix).substr(6));
      const auto type_prefix=std::string(core::effect_type_name(effect.type))+"_";
      if (suffix.starts_with(type_prefix)) suffix.erase(0,type_prefix.size());
      if (suffix.starts_with("levels.")) suffix.erase(0,7);
      if(effect.type==core::EffectType::curves && suffix.starts_with("curves.")) {
        bool found{};
        for(std::size_t channel=0;channel<effect.curves.channels.size() && !found;++channel)
          for(std::size_t point=0;point<effect.curves.channels[channel].size();++point) {
            const auto prefix=core::effect_curve_point_field(channel,effect.curves.channels[channel][point].id,{});
            if(!suffix.starts_with(prefix)) continue;
            suffix=std::string(core::kEffectChannelNames[channel])+".Point "+std::to_string(point+1)+"."+suffix.substr(prefix.size());
            found=true; break;
          }
        if(!found) return QStringLiteral("Curves · Missing Point");
      }
      if(effect.type==core::EffectType::echo && suffix.starts_with("echo.")) {
        bool found{};
        for(std::size_t channel=0;channel<effect.echo_profiles.size() && !found;++channel)
          for(std::size_t point=0;point<effect.echo_profiles[channel].size();++point) {
            const auto prefix=core::effect_echo_point_field(channel,effect.echo_profiles[channel][point].id,{});
            if(!suffix.starts_with(prefix)) continue;
            suffix=std::string(core::kEchoProfileNames[channel])+".Point "+std::to_string(point+1)+"."+suffix.substr(prefix.size());
            found=true; break;
          }
        if(!found) return QStringLiteral("Echo · Missing Point");
      }
      auto field=QString::fromStdString(suffix);
      field.replace('_',' '); field.replace('.',QStringLiteral(" · "));
      if (!field.isEmpty()) field[0]=field[0].toUpper();
      return QStringLiteral("%1 · %2").arg(QString::fromUtf8(core::effect_type_display_name(effect.type).data()),field);
    }
    return QStringLiteral("Missing FX Parameter");
  }
  if (!track.property.starts_with("appearance.entry.")) return {};
  const auto* entries=document.appearance.appearance_entries({document.appearance.find_style_definition(track.owner)
      ? core::AppearanceOwnerKind::style_definition : core::AppearanceOwnerKind::base,track.owner});
  if (entries) {
    int fills{},strokes{};
    for (const auto& entry : *entries) {
      const bool fill=entry.kind==core::AppearanceEntryKind::fill;
      const auto label=QStringLiteral("%1 %2").arg(fill ? "Fill" : "Stroke").arg(fill ? ++fills : ++strokes);
      if (track.property==core::appearance_color_animation_property(entry.id)) return label+" Color";
      for(std::size_t index=0;index<entry.dash_pattern.size();++index)
        if(track.property==core::stroke_dash_animation_property(entry.id,entry.dash_pattern[index].id))
          return label+QStringLiteral(" · Dash part %1 · Length").arg(index+1);
      for(std::size_t index=0;index<entry.stroke_width_profile.size();++index) {
        const auto& point=entry.stroke_width_profile[index];
        const auto prefix="appearance.entry."+entry.id.text()+".width.point."+point.id.text()+".";
        if(!track.property.starts_with(prefix)) continue;
        auto field=QString::fromStdString(track.property.substr(prefix.size()));
        if(!field.isEmpty()) field[0]=field[0].toUpper();
        return label+QStringLiteral(" · Width point %1 · ").arg(index+1)+field;
      }
      const auto compositing_prefix="appearance.entry."+entry.id.text()+".compositing.";
      if(track.property.starts_with(compositing_prefix)) {
        auto field=QString::fromStdString(track.property.substr(compositing_prefix.size()));
        field.replace('_',' '); if(!field.isEmpty()) field[0]=field[0].toUpper();
        return label+QStringLiteral(" · ")+field;
      }
      const auto stroke_prefix="appearance.entry."+entry.id.text()+".stroke.";
      if(track.property.starts_with(stroke_prefix)) {
        auto suffix=track.property.substr(stroke_prefix.size());
        if(suffix.starts_with("stroke_")) suffix.erase(0,7);
        auto field=QString::fromStdString(suffix); field.replace('_',' ');
        if(!field.isEmpty()) field[0]=field[0].toUpper();
        return label+QStringLiteral(" · ")+field;
      }
      const auto noise_prefix="appearance.entry."+entry.id.text()+".noise.";
      if(track.property.starts_with(noise_prefix)) {
        return label+QStringLiteral(" · Noise · ")+noise_animation_field_label(entry.material.noise,std::string_view(track.property).substr(noise_prefix.size()));
      }
      for(const auto* kind:{"material","path_material"}) {
      const auto material_prefix="appearance.entry."+entry.id.text()+"."+kind+".";
      if(track.property.starts_with(material_prefix)) {
        auto field=QString::fromStdString(track.property.substr(material_prefix.size()));
        field.replace('_',' '); field.replace('.',QStringLiteral(" · "));
        if(field.startsWith("sdf ")) field.replace(0,3,QStringLiteral("SDF"));
        else if(!field.isEmpty()) field[0]=field[0].toUpper();
        return label+QStringLiteral(" · Material · ")+field;
      }
      }
      for (bool path : {false,true}) {
        if (path && !entry.path_length_material) continue;
        const auto& stops=path ? entry.path_length_material->stops : entry.material.stops;
        for (std::size_t i=0;i<stops.size();++i) for (const auto* field : {"color","offset"})
          if (track.property==core::gradient_stop_animation_property(entry.id,stops[i].id,field,path))
            return QStringLiteral("%1 · Stop %2 %3").arg(label).arg(i+1).arg(QString::fromUtf8(field)=="color" ? "Color" : "Location");
      }
    }
  }
  return QStringLiteral("Missing Appearance Parameter");
}

}  // namespace vecto::ui::windows
