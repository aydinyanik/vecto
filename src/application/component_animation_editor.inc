namespace {
void restore_keyed_gradient_base(Document& candidate, const Document& source,
    const AnimationPropertyAddress& address) {
  const auto base=animation_base_value(source,address.owner,address.property);
  if(!base) return; // Newly inserted stops establish their own base intent.
  if(const auto* swatch=candidate.swatches.find_swatch(address.owner)) {  // SWATCH-002 gradient swatch stops.
    auto stops=swatch->stops;
    for(auto& stop:stops) {
      if(address.property==swatch_stop_property(stop.id,"offset")) stop.offset=std::get<double>(*base);
      else if(address.property==swatch_stop_property(stop.id,"color")) stop.color=std::get<Color>(*base);
      else if(address.property==swatch_stop_property(stop.id,"midpoint")) stop.midpoint=std::get<double>(*base);
      else if(address.property==swatch_stop_property(stop.id,"interpolation")) {
        const auto* name=std::get_if<std::string>(&*base);
        const auto mode=name ? parse_gradient_stop_interpolation(*name) : std::nullopt;
        if(!mode) return;
        stop.interpolation=*mode;
      }
      else continue;
      (void)candidate.swatches.set_swatch_stops(address.owner,std::move(stops));
      return;
    }
    return;
  }
  const auto target = appearance_property_target(candidate, address.owner, address.property);
  auto* entries = candidate.appearance.mutable_appearance_entries(target); if(!entries) return;
  for (auto& entry : *entries)
    for (auto& point : entry.material.freeform_points) {
      if (address.property == freeform_point_animation_property(entry.id, point.id, "u")) {
        point.uv.x = std::get<double>(*base); return;
      }
      if (address.property == freeform_point_animation_property(entry.id, point.id, "v")) {
        point.uv.y = std::get<double>(*base); return;
      }
      if (address.property == freeform_point_animation_property(entry.id, point.id, "opacity")) {
        point.opacity = std::get<double>(*base); return;
      }
    }
  for(auto& entry:*entries) for(const bool path:{false,true}) {
    if(path && !entry.path_length_material) continue;
    auto& stops=path ? entry.path_length_material->stops : entry.material.stops;
    for(auto& stop:stops) {
      if(address.property==gradient_stop_animation_property(entry.id,stop.id,"offset",path)) {
        stop.offset=std::get<double>(*base);
        std::stable_sort(stops.begin(),stops.end(),[](const auto& a,const auto& b) {
          return a.offset==b.offset ? a.id.text()<b.id.text() : a.offset<b.offset;
        });
        return;
      }
      if(address.property==gradient_stop_animation_property(entry.id,stop.id,"color",path)) {
        stop.color=std::get<Color>(*base); return;
      }
      // Stop shape channels keep their authored base too (CORE-033).
      if(address.property==gradient_stop_animation_property(entry.id,stop.id,"midpoint",path)) {
        stop.midpoint=std::get<double>(*base); return;
      }
      if(address.property==gradient_stop_animation_property(entry.id,stop.id,"interpolation",path)) {
        if(const auto* name=std::get_if<std::string>(&*base))
          if(const auto mode=parse_gradient_stop_interpolation(*name)) stop.interpolation=*mode;
        return;
      }
    }
  }
}
}

bool EditorCore::key_component_edits(Document& candidate,
    const std::vector<AnimationPropertyAddress>& addresses) {
  for (const auto& address : addresses) {
    const auto type=animatable_property_type(candidate,address.owner,address.property);
    if (!type) continue;
    if (!animation_component_editable(candidate,address)) return false;
    const auto* track=candidate.find_base_animation_track(address.owner,address.property);
    if (track ? !track->enabled : !timeline_.auto_key) continue;
    const auto value=animation_base_value(candidate,address.owner,address.property);
    if (!value || !candidate.upsert_animation_key(address.owner,address.property,
        timeline_.current_frame,*value,continuous_animation_type(*type) ? timeline_.default_interpolation : AnimationInterpolation::step)) return false;
    restore_keyed_gradient_base(candidate,session_.document,address);
  }
  return true;
}

ActionResult TimelineCommands::component_animation_command(
    const std::vector<AnimationPropertyAddress>& addresses, ComponentKeyCommand command,
    ColorHueRoute route) {
  // With a layer selected, a command that would change a channel it cannot hold says why.
  if (command != ComponentKeyCommand::copy)
    for (const auto& address : addresses) {
      auto refusal = command == ComponentKeyCommand::set
          ? selected_layer_edit_refusal(editor_.session_.document, address.owner, address.property, editor_.timeline_.current_frame)
          : selected_layer_channel_refusal(editor_.session_.document, address.owner, address.property);
      if (!refusal.empty()) return failure(std::move(refusal));
    }
  if (std::ranges::any_of(addresses, [&](const auto& address) { return editor_.view_property(address.property); })) {
    std::vector<std::string> properties;
    for (const auto& address : addresses)
      if (std::ranges::find(properties, address.property) == properties.end()) properties.push_back(address.property);
    return editor_.view_key_command(properties, command);
  }
  if (!editor_.session_.document_open || (editor_.session_.transaction && !std::ranges::all_of(addresses, [&](const auto& address) {
         return animatable_property_type(editor_.session_.document, address.owner, address.property) == AnimationValueType::color ||
             parse_color_component_property(address.property) ||
            address.property.starts_with(kPathPointAnimationPrefix);
      }))) return failure("finish the active transaction first");
  std::vector<AnimationPropertyAddress> targets;
  for (const auto& address : addresses) {
    if (!animation_component_editable(editor_.session_.document,address)) return failure("component target is missing or locked");
    if (std::ranges::find(targets,address)==targets.end()) targets.push_back(address);
  }
  if (targets.empty()) return failure("select an editable component first");
  if (command==ComponentKeyCommand::copy) {
    const auto& address=targets.front();
    const auto* track=editor_.session_.document.find_base_animation_track(address.owner,address.property);
    if (!track) return failure("there is no track to copy");
    editor_.timeline_.animation_track_clipboard=*track; return success();
  }
  if (editor_.session_.transaction && !editor_.session_.transaction->key_selection) editor_.session_.transaction->key_selection = editor_.timeline_.timeline_selection;
  const auto before=editor_.snapshot();
  Document candidate=editor_.session_.document;
  bool changed{};
  for (const auto& address : targets) {
    const auto* track=candidate.find_base_animation_track(address.owner,address.property);
    if (command==ComponentKeyCommand::set) {
      if (track && track->enabled && track->value_type==AnimationValueType::number && track->keys.size()>=2 &&
          editor_.timeline_.current_frame>track->keys.front().frame && editor_.timeline_.current_frame<track->keys.back().frame &&
          std::ranges::find(track->keys,editor_.timeline_.current_frame,&AnimationKey::frame)==track->keys.end()) {
        const auto id=track->id;
        if (!candidate.insert_animation_key_preserving_curve(id,editor_.timeline_.current_frame)) return failure("curve insertion rejected atomically");
        changed=true; continue;
      }
      auto value=animation_base_value(address.property.starts_with("text.") || parse_color_component_property(address.property)
          ? editor_.session.evaluated_document() : candidate,address.owner,address.property);
      const auto property = text_unranged_property(address.property);
      if (const auto* text = editor_.session.evaluated_document().find_text(address.owner); text && text_typography_property(property)) {
        const auto range = text_property_range(*text, address.property);
        const bool typing = range && range->start == range->end && editor_.session_.text_edit &&
            editor_.session_.text_edit->owner == address.owner && editor_.session_.text_edit->selection_start() == range->start &&
            editor_.session_.text_edit->selection_end() == range->end && !text_typography_property(property)->paragraph;
        const auto displayed = typing ? text_typing_value(editor_, *text, property)
            : text_typography_value(*text, property, range ? range->start : 0);
        value = std::visit([](const auto& v) -> AnimationValue { return v; }, displayed);
      }
      if (track) if (auto sampled=sample_track(*track,editor_.timeline_.current_frame)) value=sampled;
      if (!value || !candidate.upsert_animation_key(address.owner,address.property,editor_.timeline_.current_frame,*value,
          editor_.timeline_.default_interpolation)) return failure("component key creation rejected atomically");
      changed=true;
    } else if (command==ComponentKeyCommand::clear_key && track) {
      const auto key=std::ranges::find(track->keys,editor_.timeline_.current_frame,&AnimationKey::frame);
      if (key!=track->keys.end()) {
        if (!candidate.delete_animation_keys({{track->id,key->id}})) return failure("key deletion rejected");
        changed=true;
      }
    } else if (command==ComponentKeyCommand::clear_track && track) {
      const auto id=track->id;
      if (!candidate.delete_animation_track(id)) return failure("track deletion rejected");
      changed=true;
    } else if (command==ComponentKeyCommand::hue_route && track) {
      const auto id=track->id;
      if (!candidate.set_animation_color_hue_route(id,route)) return failure("hue route rejected");
      changed=true;
    } else if (command==ComponentKeyCommand::paste) {
      if (!editor_.timeline_.animation_track_clipboard || editor_.timeline_.animation_track_clipboard->value_type !=
          animatable_property_type(candidate,address.owner,address.property)) return failure("incompatible track clipboard");
      if (!candidate.paste_animation_track(*editor_.timeline_.animation_track_clipboard, address))
        return failure("track paste rejected atomically");
      changed=true;
    }
  }
  if (!changed) return failure("no matching component key or track");
  std::vector<Uuid> owners; for (const auto& address : targets) owners.push_back(address.owner);
  const auto normalization = plan_layer_3d_normalization(editor_.session_.document, candidate, owners);
  if (const auto result = Layer3DAuthoring(editor_.hierarchy).apply(candidate, normalization); !result.ok) return result;
  publish_component_edit(editor_.session_.document,std::move(candidate),owners);
  std::erase_if(editor_.timeline_.timeline_selection.tracks,[&](const Uuid& id){return !editor_.session_.document.find_base_animation_track(id);});
  std::erase_if(editor_.timeline_.timeline_selection.keys,[&](const TrackKeyRef& ref){
    const auto* track=editor_.session_.document.find_base_animation_track(ref.track);
    return !track || std::ranges::find(track->keys,ref.key,&AnimationKey::id)==track->keys.end();
  });
  if (editor_.timeline_.timeline_selection.primary_key && std::ranges::find(editor_.timeline_.timeline_selection.keys,*editor_.timeline_.timeline_selection.primary_key)==editor_.timeline_.timeline_selection.keys.end())
    editor_.timeline_.timeline_selection.primary_key.reset();
  editor_.evaluate();
  if (!editor_.session_.transaction && !editor_.session_.text_edit) editor_.push_history("Edit Component Animation",before);
  return success();
}
