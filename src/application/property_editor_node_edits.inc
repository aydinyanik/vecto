      else if (const auto *group_source = candidate.find_group(id)) {
        auto group = *group_source;
        if (edit.id == kParticle3DConditionProperty || edit.id == kParticle3DConditionExtract ||
            edit.id == kParticle3DConditionComparison || edit.id == kParticle3DConditionCombine || edit.id == kParticle3DConditionBypass) {
          if(!group.particles_3d || group.particles_3d->role!=Particle3DRole::condition)return failure("Select a 3D particle Condition");
          auto& value=*group.particles_3d;
          if(edit.id==kParticle3DConditionBypass) {
            const auto* enabled=std::get_if<bool>(&edit.value);if(!enabled)return failure("Choose enabled or disabled");
            value.condition_bypass=*enabled;
          } else {
            const auto* name=std::get_if<std::string>(&edit.value);
            const auto choices=edit.id==kParticle3DConditionProperty?std::span<const std::string_view>(kParticle3DConditionProperties):
                edit.id==kParticle3DConditionExtract?std::span<const std::string_view>(kParticle3DExtracts):
                edit.id==kParticle3DConditionComparison?std::span<const std::string_view>(kParticle3DComparisons):
                std::span<const std::string_view>(kParticle3DCombines);
            const auto found=name?std::ranges::find(choices,std::string_view(*name)):choices.end();
            if(found==choices.end())return failure("Choose a listed Condition option");
            const auto index=std::uint8_t(found-choices.begin());
            if(edit.id==kParticle3DConditionProperty)value.condition_property=Particle3DConditionProperty(index);
            else if(edit.id==kParticle3DConditionExtract)value.condition_extract=Particle3DExtract(index);
            else if(edit.id==kParticle3DConditionComparison)value.condition_comparison=Particle3DComparison(index);
            else value.condition_combine=Particle3DCombine(index);
          }
        } else if (edit.id == kParticle3DGridChange || edit.id == kParticle3DGridPlane || edit.id == kParticle3DGridTurn ||
            edit.id == kParticle3DGridSnap) {
          if(!group.particles_3d || group.particles_3d->role!=Particle3DRole::grid_flow)return failure("Select a 3D particle Grid Flow");
          auto& value=*group.particles_3d;
          if(edit.id==kParticle3DGridSnap) {
            const auto* enabled=std::get_if<bool>(&edit.value);
            if(!enabled)return failure("Choose enabled or disabled");
            value.grid_snap=*enabled;
          } else {
            const auto* name=std::get_if<std::string>(&edit.value);
            const auto choices=edit.id==kParticle3DGridChange?std::span<const std::string_view>(kParticle3DGridChanges):
                edit.id==kParticle3DGridPlane?std::span<const std::string_view>(kParticle3DGridPlanes):
                std::span<const std::string_view>(kParticle3DGridTurns);
            const auto found=name?std::ranges::find(choices,std::string_view(*name)):choices.end();
            if(found==choices.end())return failure("Choose a listed Grid Flow option");
            const auto index=std::uint8_t(found-choices.begin());
            if(edit.id==kParticle3DGridChange)value.grid_change=Particle3DGridChange(index);
            else if(edit.id==kParticle3DGridPlane)value.grid_plane=Particle3DGridPlane(index);
            else value.grid_turn=Particle3DGridTurn(index);
          }
        } else if (const auto* list=particle_3d_object_list(edit.id)) {
          // Structural and not animated (7.4): Solids and glTF models on the operator's artboard
          // (Avoid's Objects, Follow Surface's Surfaces). Add, per-entry replace/remove, clear;
          // one undo step per edit.
          const std::string noun(list->noun);
          if(!group.particles_3d || group.particles_3d->role!=list->role)return failure("Select a 3D particle "+noun);
          const auto* text_value=std::get_if<std::string>(&edit.value);
          auto& objects=(*group.particles_3d).*list->member;
          const auto choose="Choose a Solid or a glTF model on this "+noun+"'s artboard";
          // Why `value` cannot be listed, or empty when it can.
          const auto refusal=[&](const std::string& value)->std::string {
            if(!is_uuid_v7(value))return choose;
            const Uuid object{value};
            const auto* board=candidate.owning_artboard(id);
            if(!candidate.contains_node(object) || !board || candidate.owning_artboard(object)!=board)return choose;
            return particle_3d_surface_refusal(candidate,object,list->noun);
          };
          const auto action=std::string_view(edit.id).substr(list->prefix.size());
          if(action=="add") {
            if(!text_value)return failure(choose);
            if(const auto why=refusal(*text_value);!why.empty())return failure(why);
            if(std::ranges::find(objects,Uuid{*text_value})==objects.end()) {
              if(objects.size()>=kParticle3DAvoidObjectLimit)return failure("This "+noun+" lists at most 8 objects; remove one first");
              objects.push_back(Uuid{*text_value});
            }
          } else if(action=="clear") {
            objects.clear();
          } else {
            const auto entry=object_field_source_entry(edit.id,list->prefix);
            const bool replace=edit.id.ends_with(".source");
            if(!entry || !(replace || edit.id.ends_with(".remove")))return failure("Invalid "+noun+" object entry edit");
            if(replace && !text_value)return failure(choose);
            if(replace && !text_value->empty())if(const auto why=refusal(*text_value);!why.empty())return failure(why);
            // Reassigning an entry its own object changes nothing; only another entry's
            // object is a duplicate to remove.
            const bool unchanged=replace && !text_value->empty() && Uuid{*text_value}==*entry;
            // A mixed selection edits only the operators that hold the entry.
            if(const auto at=std::ranges::find(objects,*entry);at!=objects.end() && !unchanged) {
              if(!replace || text_value->empty() || std::ranges::find(objects,Uuid{*text_value})!=objects.end())objects.erase(at);
              else *at=Uuid{*text_value};
            }
          }
        } else if (edit.id == kParticle3DAvoidResponse || edit.id == kParticle3DAvoidBlocked || edit.id == kParticle3DAvoidOwn ||
            edit.id == kParticle3DAvoidTrails) {
          if(!group.particles_3d || group.particles_3d->role!=Particle3DRole::avoid)return failure("Select a 3D particle Avoid");
          auto& value=*group.particles_3d;
          if(edit.id==kParticle3DAvoidOwn || edit.id==kParticle3DAvoidTrails) {
            const auto* enabled=std::get_if<bool>(&edit.value);
            if(!enabled)return failure("Choose enabled or disabled");
            (edit.id==kParticle3DAvoidOwn?value.avoid_own:value.avoid_trails)=*enabled;
          } else {
            const auto* name=std::get_if<std::string>(&edit.value);
            const auto choices=edit.id==kParticle3DAvoidResponse?std::span<const std::string_view>(kParticle3DAvoidResponses):
                std::span<const std::string_view>(kParticle3DAvoidBlockedModes);
            const auto found=name?std::ranges::find(choices,std::string_view(*name)):choices.end();
            if(found==choices.end())return failure("Choose a listed Avoid option");
            const auto index=std::uint8_t(found-choices.begin());
            if(edit.id==kParticle3DAvoidResponse)value.avoid_response=Particle3DAvoidResponse(index);
            else value.avoid_blocked=Particle3DAvoidBlocked(index);
          }
        } else if (edit.id == kParticle3DSurfaceMovement || edit.id == kParticle3DSurfaceSeparate) {
          if(!group.particles_3d || group.particles_3d->role!=Particle3DRole::surface_follow)
            return failure("Select a 3D particle Follow Surface");
          const auto* enabled=std::get_if<bool>(&edit.value);
          if(!enabled)return failure("Choose enabled or disabled");
          (edit.id==kParticle3DSurfaceMovement?group.particles_3d->surface_movement:group.particles_3d->surface_separate)=*enabled;
        } else if (edit.id == kParticle3DDistribution) {
          if(!group.particles_3d || !particle_3d_emitter(group.particles_3d->role))return failure("Select a 3D particle Emitter");
          const auto* name=std::get_if<std::string>(&edit.value);
          const auto found=name?std::ranges::find(kParticle3DDistributions,std::string_view(*name)):kParticle3DDistributions.end();
          if(found==kParticle3DDistributions.end())return failure("Choose Random or Even");
          group.particles_3d->distribution=Particle3DDistribution(found-kParticle3DDistributions.begin());
        } else if (edit.id == kParticle3DFormOperation || edit.id == kParticle3DFormDistribution ||
            edit.id == kParticle3DFormApproach || edit.id == kParticle3DFormArrival || edit.id == kParticle3DFormBraking ||
            edit.id == kParticle3DFormAlign) {
          if(!group.particles_3d || group.particles_3d->role!=Particle3DRole::form)return failure("Select a 3D particle Form");
          auto& value=*group.particles_3d;
          if(edit.id==kParticle3DFormBraking || edit.id==kParticle3DFormAlign) {
            const auto* enabled=std::get_if<bool>(&edit.value);
            if(!enabled)return failure("Choose enabled or disabled");
            (edit.id==kParticle3DFormBraking?value.form_braking:value.form_align)=*enabled;
          } else {
            const auto* name=std::get_if<std::string>(&edit.value);
            const auto choices=edit.id==kParticle3DFormOperation?std::span<const std::string_view>(kParticle3DFormOperations):
                edit.id==kParticle3DFormDistribution?std::span<const std::string_view>(kParticle3DFormDistributions):
                edit.id==kParticle3DFormApproach?std::span<const std::string_view>(kParticle3DFormApproaches):
                std::span<const std::string_view>(kParticle3DFormArrivals);
            const auto found=name?std::ranges::find(choices,std::string_view(*name)):choices.end();
            if(found==choices.end())return failure("Choose a listed Form option");
            const auto index=std::uint8_t(found-choices.begin());
            if(edit.id==kParticle3DFormOperation)value.form_operation=Particle3DFormOperation(index);
            else if(edit.id==kParticle3DFormDistribution)value.form_distribution=Particle3DFormDistribution(index);
            else if(edit.id==kParticle3DFormApproach)value.form_approach=Particle3DFormApproach(index);
            else value.form_arrival=Particle3DFormArrival(index);
          }
        } else if (edit.id == kParticle3DConnectBlend || edit.id == kParticle3DConnectColor || edit.id == kParticle3DConnectFade ||
            edit.id == kParticle3DConnectLineColor) {
          if(!group.particles_3d || group.particles_3d->role!=Particle3DRole::connect)return failure("Select a 3D particle Connect");
          auto& value=*group.particles_3d;
          if(edit.id==kParticle3DConnectFade) {
            const auto* enabled=std::get_if<bool>(&edit.value);
            if(!enabled)return failure("Choose enabled or disabled");
            value.connect_fade=*enabled;
          } else if(edit.id==kParticle3DConnectLineColor) {
            const auto* color=std::get_if<Color>(&edit.value);
            if(!color)return failure("Choose a color");
            value.connect_color=*color;
          } else {
            const auto* name=std::get_if<std::string>(&edit.value);
            const auto choices=edit.id==kParticle3DConnectBlend?std::span<const std::string_view>(kParticle3DBlends):
                std::span<const std::string_view>(kParticle3DConnectColors);
            const auto found=name?std::ranges::find(choices,std::string_view(*name)):choices.end();
            if(found==choices.end())return failure("Choose a listed Connect option");
            const auto index=std::uint8_t(found-choices.begin());
            if(edit.id==kParticle3DConnectBlend)value.connect_blend=Particle3DBlend(index);
            else value.connect_color_mode=Particle3DConnectColor(index);
          }
        } else if (edit.id == kParticle3DKaleidoscopeMirrorX || edit.id == kParticle3DKaleidoscopeMirrorY ||
            edit.id == kParticle3DKaleidoscopeMirrorZ || edit.id == kParticle3DKaleidoscopeRadial ||
            edit.id == kParticle3DKaleidoscopeAlternate || edit.id == kParticle3DKaleidoscopeAxis) {
          if(!group.particles_3d || group.particles_3d->role!=Particle3DRole::kaleidoscope)
            return failure("Select a 3D particle Kaleidoscope");
          auto& value=*group.particles_3d;
          if(edit.id==kParticle3DKaleidoscopeAlternate) {
            const auto* enabled=std::get_if<bool>(&edit.value);
            if(!enabled)return failure("Choose enabled or disabled");
            value.kaleidoscope_alternate=*enabled;
          } else {
            const auto* name=std::get_if<std::string>(&edit.value);
            const bool radial=edit.id==kParticle3DKaleidoscopeRadial,axis=edit.id==kParticle3DKaleidoscopeAxis;
            const auto choices=radial?std::span<const std::string_view>(kParticle3DKaleidoscopeRadials):
                axis?std::span<const std::string_view>(kParticle3DKaleidoscopeAxes):
                std::span<const std::string_view>(kParticle3DKaleidoscopeMirrors);
            const auto found=name?std::ranges::find(choices,std::string_view(*name)):choices.end();
            if(found==choices.end())return failure("Choose a listed Kaleidoscope option");
            const auto index=std::uint8_t(found-choices.begin());
            if(radial)value.kaleidoscope_radial=Particle3DKaleidoscopeRadial(index);
            else if(axis)value.kaleidoscope_axis=Particle3DKaleidoscopeAxis(index);
            else {
              const std::size_t mirror_axis=edit.id==kParticle3DKaleidoscopeMirrorX?0:edit.id==kParticle3DKaleidoscopeMirrorY?1:2;
              value.kaleidoscope_mirror[mirror_axis]=Particle3DKaleidoscopeMirror(index);
            }
          }
        } else if (edit.id == kParticle3DChangeTarget || edit.id == kParticle3DEventSource || edit.id == kParticle3DSpawnCondition) {
          // Structural and not animated: a Particle Group of the same system, or none; a Source
          // may also name the system or another emitter, a spawn Condition a Condition object.
          const auto* text_value=std::get_if<std::string>(&edit.value);
          const bool change=edit.id==kParticle3DChangeTarget,condition=edit.id==kParticle3DSpawnCondition;
          if(!group.particles_3d || group.particles_3d->role!=(change?Particle3DRole::change_group:Particle3DRole::emitter) || !text_value)
            return failure(change?"Select a 3D particle Change Group":"Select a 3D particle Emitter");
          auto& reference=condition?group.particles_3d->condition:group.particles_3d->target;
          if(text_value->empty())reference=Uuid{};
          else {
            const auto wanted=change?"Choose a Particle Group of this system":condition?"Choose a Condition of this system":
                "Choose a Particle Group, Emitter or the System of this emitter";
            if(!is_uuid_v7(*text_value))return failure(wanted);
            const auto system_of=[&](Uuid node)->std::optional<Uuid> {
              for(auto owner=candidate.parent_of(node);owner;owner=candidate.parent_of(*owner))
                if(const auto* parent=candidate.find_group(*owner);parent && parent->particles_3d &&
                    parent->particles_3d->role==Particle3DRole::system)return *owner;
              return std::nullopt;
            };
            const Uuid target{*text_value};const auto* chosen=candidate.find_group(target);
            const auto system=system_of(id);
            const auto role=chosen && chosen->particles_3d?std::optional{chosen->particles_3d->role}:std::nullopt;
            const bool accepted=condition?role==Particle3DRole::condition:
                role==Particle3DRole::group || (!change && role==Particle3DRole::emitter && target!=id);
            const bool whole=!change && !condition && system && target==*system;
            if(!whole && (!accepted || !system || system_of(target)!=system))return failure(wanted);
            reference=target;
          }
        } else if (edit.id == kParticle3DEmitterSource) {
          // Structural and not animated (4.2): a still image, paint layer, glTF model, Solid or
          // vector object on the emitter's artboard, or none. Branches holding 3D particles
          // (the emitter's own system among them) would evaluate particles inside particles.
          const auto* text_value=std::get_if<std::string>(&edit.value);
          if(!group.particles_3d || !particle_3d_emitter(group.particles_3d->role) || !text_value)
            return failure("Select a 3D particle Emitter");
          if(text_value->empty())group.particles_3d->source=Uuid{};
          else {
            constexpr auto wanted="Choose an image, paint layer, glTF model, Solid or vector object on this emitter's "
                "artboard, not one holding 3D particles";
            if(!is_uuid_v7(*text_value))return failure(wanted);
            const Uuid target{*text_value};const auto* image=candidate.raster.find_image(target);
            const auto* board=candidate.owning_artboard(id);const auto* source_board=candidate.owning_artboard(target);
            const auto* target_group=candidate.find_group(target);
            const bool vector=candidate.find_primitive(target) || candidate.find_path(target) || candidate.find_text(target) ||
                candidate.find_boolean(target) || candidate.find_blend(target) || candidate.find_generate_modifier(target) ||
                (target_group && !target_group->particles_3d);
            bool particles=false;
            for(std::vector<Uuid> pending{target};!pending.empty() && !particles;) {
              const auto at=pending.back();pending.pop_back();
              if(const auto* nested=candidate.find_group(at);nested && nested->particles_3d)particles=true;
              if(const auto* children=candidate.children_of(at))pending.insert(pending.end(),children->begin(),children->end());
            }
            if((!image && !candidate.raster.find_paint_layer(target) && !vector) || (image && image->video) || particles ||
                !board || !source_board || board->id!=source_board->id)return failure(wanted);
            group.particles_3d->source=target;
          }
        } else if (edit.id == kParticle3DColor || edit.id == kParticle3DShape || edit.id == kParticle3DBlend || edit.id == kParticle3DSpritePick || edit.id == kParticle3DVisibility || edit.id == kParticle3DFog || edit.id == kParticle3DFogColor ||
            edit.id == kParticle3DMotionBlur || edit.id == kParticle3DOverrideAppearance || edit.id == kParticle3DEmitterShape ||
            edit.id == kParticle3DEmitFrom || edit.id == kParticle3DDirection || edit.id == kParticle3DEmission || edit.id == kParticle3DShutter ||
            edit.id == kParticle3DCache || edit.id == kParticle3DCacheRetime || edit.id == kParticle3DCacheOutside ||
            edit.id == kParticle3DColliderShape || edit.id == kParticle3DCollideSide || edit.id == kParticle3DCollision ||
            edit.id == kParticle3DSpeedMode || edit.id == kParticle3DKillMode || edit.id == kParticle3DKillShape || edit.id == kParticle3DKillSide ||
            edit.id == kParticle3DSpinAxis || edit.id == kParticle3DAlignAxis || edit.id == kParticle3DFollowEnd ||
            edit.id == kParticle3DSpriteTiming || edit.id == kParticle3DTrailBlend || edit.id == kParticle3DTrailColor ||
            edit.id == kParticle3DNeighbourMode || edit.id == kParticle3DNeighbours ||
            edit.id == kParticle3DInheritColor || edit.id == kParticle3DImageWeight || edit.id == kParticle3DObjectEmit ||
            edit.id == kParticle3DObjectFill || edit.id == kParticle3DCastShadows || edit.id == kParticle3DReceiveShadows) {
          const auto role=group.particles_3d?std::optional{group.particles_3d->role}:std::nullopt;
          const bool system_owned=edit.id==kParticle3DVisibility || edit.id==kParticle3DMotionBlur || edit.id==kParticle3DShutter ||
              edit.id==kParticle3DFog || edit.id==kParticle3DFogColor || edit.id==kParticle3DCache ||
              edit.id==kParticle3DCacheRetime || edit.id==kParticle3DCacheOutside;
          const bool emitter_owned=edit.id==kParticle3DEmitterShape || edit.id==kParticle3DEmitFrom || edit.id==kParticle3DDirection ||
              edit.id==kParticle3DEmission || edit.id==kParticle3DInheritColor || edit.id==kParticle3DImageWeight || edit.id==kParticle3DObjectEmit ||
              edit.id==kParticle3DObjectFill;
          const bool collide_owned=edit.id==kParticle3DColliderShape || edit.id==kParticle3DCollideSide || edit.id==kParticle3DCollision;
          const bool speed_owned=edit.id==kParticle3DSpeedMode;
          const bool kill_owned=edit.id==kParticle3DKillMode || edit.id==kParticle3DKillShape || edit.id==kParticle3DKillSide;
          const bool spin_owned=edit.id==kParticle3DSpinAxis,align_owned=edit.id==kParticle3DAlignAxis,follow_owned=edit.id==kParticle3DFollowEnd;
          const bool sprite_owned=edit.id==kParticle3DSpriteTiming;
          const bool trail_owned=edit.id==kParticle3DTrailBlend || edit.id==kParticle3DTrailColor;
          const bool neighbour_owned=edit.id==kParticle3DNeighbourMode || edit.id==kParticle3DNeighbours;
          if(!role || (system_owned && *role!=Particle3DRole::system) || (emitter_owned && !particle_3d_emitter(*role)) ||
              (collide_owned && *role!=Particle3DRole::collide) || (speed_owned && *role!=Particle3DRole::speed) ||
              (kill_owned && *role!=Particle3DRole::kill) || (spin_owned && *role!=Particle3DRole::spin) ||
              (align_owned && *role!=Particle3DRole::align) || (follow_owned && *role!=Particle3DRole::follow) ||
              (sprite_owned && *role!=Particle3DRole::sprite) || (trail_owned && *role!=Particle3DRole::trail) ||
              (neighbour_owned && *role!=Particle3DRole::repel && *role!=Particle3DRole::flock) ||
              (edit.id==kParticle3DOverrideAppearance && *role!=Particle3DRole::group) ||
              (!system_owned && !emitter_owned && !collide_owned && !speed_owned && !kill_owned && !spin_owned && !align_owned && !follow_owned && !sprite_owned && !trail_owned && !neighbour_owned && edit.id!=kParticle3DOverrideAppearance && !particle_3d_has_appearance(*role)))
            return failure(system_owned?"Select a 3D Particle System":emitter_owned?"Select a 3D particle Emitter":collide_owned?"Select a 3D particle Collide":
                speed_owned?"Select a 3D particle Speed":kill_owned?"Select a 3D particle Kill":
                spin_owned?"Select a 3D particle Spin":align_owned?"Select a 3D particle Align":follow_owned?"Select a 3D particle Follow Path":sprite_owned?"Select a 3D particle Sprite":trail_owned?"Select a 3D particle Trail":neighbour_owned?"Select a 3D particle Repel or Flock":
                edit.id==kParticle3DOverrideAppearance?"Select a Particle Group":"Select a 3D particle Emitter or Group");
          auto& value=*group.particles_3d;
          if(edit.id==kParticle3DVisibility || edit.id==kParticle3DMotionBlur || edit.id==kParticle3DFog || edit.id==kParticle3DOverrideAppearance ||
              edit.id==kParticle3DInheritColor || edit.id==kParticle3DCache || edit.id==kParticle3DCastShadows || edit.id==kParticle3DReceiveShadows) {
            const auto* enabled=std::get_if<bool>(&edit.value);if(!enabled)return failure("Choose enabled or disabled");
            (edit.id==kParticle3DVisibility?value.visibility:edit.id==kParticle3DMotionBlur?value.motion_blur:edit.id==kParticle3DFog?value.fog:
                edit.id==kParticle3DCache?value.cache:edit.id==kParticle3DCastShadows?value.cast_shadows:
                edit.id==kParticle3DReceiveShadows?value.receive_shadows:
                edit.id==kParticle3DInheritColor?value.inherit_color:value.override_appearance)=*enabled;
          } else if(edit.id==kParticle3DColor) {
            const auto* color=std::get_if<Color>(&edit.value);if(!color)return failure("Choose a color");
            value.look_color=*color;
          } else if(edit.id==kParticle3DFogColor) {
            const auto* color=std::get_if<Color>(&edit.value);if(!color)return failure("Choose a color");
            value.fog_color=*color;
          } else {
            const auto choices=edit.id==kParticle3DShape?std::span<const std::string_view>(kParticle3DShapes):
                edit.id==kParticle3DBlend?std::span<const std::string_view>(kParticle3DBlends):
                edit.id==kParticle3DSpritePick?std::span<const std::string_view>(kParticle3DSpritePicks):
                edit.id==kParticle3DEmitterShape?std::span<const std::string_view>(kParticle3DEmitterShapes):
                edit.id==kParticle3DDirection?std::span<const std::string_view>(kParticle3DDirections):
                edit.id==kParticle3DImageWeight?std::span<const std::string_view>(kParticle3DImageWeights):
                edit.id==kParticle3DObjectEmit?std::span<const std::string_view>(kParticle3DObjectEmits):
                edit.id==kParticle3DObjectFill?std::span<const std::string_view>(kParticle3DObjectFills):
                edit.id==kParticle3DEmission?std::span<const std::string_view>(kParticle3DEmissions):
                edit.id==kParticle3DShutter?std::span<const std::string_view>(kParticle3DShutters):
                edit.id==kParticle3DCacheRetime?std::span<const std::string_view>(kParticle3DCacheRetimes):
                edit.id==kParticle3DCacheOutside?std::span<const std::string_view>(kParticle3DCacheOutsides):
                edit.id==kParticle3DColliderShape || edit.id==kParticle3DKillShape?std::span<const std::string_view>(kParticle3DColliderShapes):
                edit.id==kParticle3DCollideSide || edit.id==kParticle3DKillSide?std::span<const std::string_view>(kParticle3DCollideSides):
                edit.id==kParticle3DCollision?std::span<const std::string_view>(kParticle3DCollisions):
                edit.id==kParticle3DSpeedMode?std::span<const std::string_view>(kParticle3DSpeedModes):
                edit.id==kParticle3DKillMode?std::span<const std::string_view>(kParticle3DKillModes):
                spin_owned?std::span<const std::string_view>(kParticle3DSpinAxes):
                align_owned?std::span<const std::string_view>(kParticle3DAlignAxes):
                follow_owned?std::span<const std::string_view>(kParticle3DFollowEnds):
                sprite_owned?std::span<const std::string_view>(kParticle3DSpriteTimings):
                edit.id==kParticle3DTrailBlend?std::span<const std::string_view>(kParticle3DBlends):
                edit.id==kParticle3DTrailColor?std::span<const std::string_view>(kParticle3DTrailColors):
                edit.id==kParticle3DNeighbourMode?std::span<const std::string_view>(kParticle3DNeighbourModes):
                edit.id==kParticle3DNeighbours?std::span<const std::string_view>(kParticle3DNeighbourScopes):
                std::span<const std::string_view>(kParticle3DEmitFroms);
            const auto* text_value=std::get_if<std::string>(&edit.value);
            const auto found=text_value?std::ranges::find(choices,*text_value):choices.end();if(found==choices.end())return failure("Choose a valid 3D particle mode");
            const auto index=found-choices.begin();
            if(edit.id==kParticle3DShape)value.look_shape=Particle3DShape(index);
            else if(edit.id==kParticle3DBlend)value.look_blend=Particle3DBlend(index);
            else if(edit.id==kParticle3DSpritePick)value.sprite_pick=Particle3DSpritePick(index);
            else if(edit.id==kParticle3DEmitterShape)value.emitter_shape=Particle3DEmitterShape(index);
            else if(edit.id==kParticle3DDirection)value.direction=Particle3DDirection(index);
            else if(edit.id==kParticle3DEmission)value.emission=Particle3DEmission(index);
            else if(edit.id==kParticle3DShutter)value.shutter=Particle3DShutter(index);
            else if(edit.id==kParticle3DCacheRetime)value.cache_retime=Particle3DCacheRetime(index);
            else if(edit.id==kParticle3DCacheOutside)value.cache_outside=Particle3DCacheOutside(index);
            else if(edit.id==kParticle3DColliderShape)value.collide_shape=Particle3DColliderShape(index);
            else if(edit.id==kParticle3DCollideSide)value.collide_side=Particle3DCollideSide(index);
            else if(edit.id==kParticle3DCollision)value.collision=Particle3DCollision(index);
            else if(edit.id==kParticle3DSpeedMode)value.speed_mode=Particle3DSpeedMode(index);
            else if(edit.id==kParticle3DKillMode)value.kill_mode=Particle3DKillMode(index);
            else if(edit.id==kParticle3DKillShape)value.kill_shape=Particle3DColliderShape(index);
            else if(edit.id==kParticle3DKillSide)value.kill_side=Particle3DCollideSide(index);
            else if(spin_owned)value.spin_axis=Particle3DSpinAxis(index);
            else if(align_owned)value.align_axis=Particle3DAlignAxis(index);
            else if(follow_owned)value.follow_end=Particle3DFollowEnd(index);
            else if(sprite_owned)value.sprite_timing=Particle3DSpriteTiming(index);
            else if(edit.id==kParticle3DTrailBlend)value.trail_blend=Particle3DBlend(index);
            else if(edit.id==kParticle3DTrailColor)value.trail_color=Particle3DTrailColor(index);
            else if(edit.id==kParticle3DNeighbourMode)value.neighbour_mode=Particle3DNeighbourMode(index);
            else if(edit.id==kParticle3DNeighbours)value.neighbours=Particle3DNeighbours(index);
            else if(edit.id==kParticle3DImageWeight)value.image_weight=Particle3DImageWeight(index);
            else if(edit.id==kParticle3DObjectEmit)value.object_emit=Particle3DObjectEmit(index);
            else if(edit.id==kParticle3DObjectFill)value.object_fill=Particle3DObjectFill(index);
            else value.emit_from=Particle3DEmitFrom(index);
          }
        } else if (edit.id == kParticle3DSpace) {
          const auto* number=std::get_if<double>(&edit.value);
          if(!group.particles_3d || group.particles_3d->role!=Particle3DRole::system || !number ||
              (*number!=0 && *number!=1))return failure("Select a 3D Particle System and choose World or Local");
          group.particles_3d->space=Particle3DSpace(int(*number));
        } else if (edit.id.starts_with("particles3d.")) {
          const auto spec = std::ranges::find(kParticle3DNumbers, edit.id, &Particle3DNumber::id);
          const auto* number = std::get_if<double>(&edit.value);
          if (!group.particles_3d || spec == kParticle3DNumbers.end() ||
              !particle_3d_property_applies(*spec, group.particles_3d->role) || !number) return failure("Select a matching 3D particle object");
          auto& value = (*group.particles_3d).*spec->member;
          value = edited_number(value, *number, edit.mode);
          if (!valid_particles_3d(*group.particles_3d)) return failure("Invalid 3D particle value");
        } else if (edit.id == "selection.include" || edit.id == "selection.exclude") {
          const auto* value = std::get_if<std::string>(&edit.value);
          std::string error;
          if (!group.selection_object || !value || !valid_selection_rules(*value, &error))
            return failure(error.empty() ? "Select a Selection Object" : error);
          (edit.id == "selection.include" ? group.selection_object->include : group.selection_object->exclude) = *value;
        } else if (edit.id.starts_with("composition.")) {
          if (!group.composition) return failure("Select an Artboard Instance");
          auto& c = *group.composition;
          if (const auto* spec = composition_number(edit.id)) {
            const auto* value = std::get_if<double>(&edit.value);
            if (!value) return failure("Artboard timing requires a number");
            c.*spec->member = edited_number(c.*spec->member, *value, edit.mode);
          } else if (auto* flag = composition_boolean(c, edit.id)) {
            const auto* value = std::get_if<bool>(&edit.value);
            if (!value) return failure("Artboard option requires a Boolean");
            *flag = *value;
          } else if (edit.id == "composition.playback") {
            const auto* value = std::get_if<std::string>(&edit.value);
            if (!value) return failure("Artboard playback requires a mode");
            const auto at = std::ranges::find(kCompositionPlaybackNames, *value);
            if (at == kCompositionPlaybackNames.end()) return failure("Invalid artboard playback mode");
            c.playback = static_cast<CompositionPlayback>(at - kCompositionPlaybackNames.begin());
          }
          if (!valid_composition(c)) return failure("Invalid artboard timing");
        } else if (edit.id.starts_with("pattern.")) {
          if (!group.pattern) return failure("Select a Pattern");
          AnimationValue value;
          if (const auto* number = std::get_if<double>(&edit.value)) {
            const auto* spec = pattern_number(edit.id);
            if (!spec) return failure("Pattern property requires a choice");
            value = edited_number(group.pattern.value().*spec->member, *number, edit.mode);
          } else if (const auto* text_value = std::get_if<std::string>(&edit.value)) value = *text_value;
          else return failure("Unsupported pattern value");
          if (!set_pattern_value(*group.pattern, edit.id, value) || !valid_pattern(*group.pattern))
            return failure("Invalid pattern value");
          // Raising Quality upscales painted layers below it, so they keep a whole-pixel period.
          if (edit.id == "pattern.quality") {
            std::vector<Uuid> stack{id};
            while (!stack.empty()) {
              const auto node = stack.back(); stack.pop_back();
              if (const auto* children = candidate.children_of(node)) stack.insert(stack.end(), children->begin(), children->end());
              const auto* layer = candidate.raster.find_paint_layer(node);
              if (!layer || layer->density >= group.pattern->quality) continue;
              if (!candidate.raster.resample_paint_layer(node, group.pattern->quality))
                return failure("A Paint Layer in this Pattern cannot be upscaled to this Quality");
              changed_ids.insert(node.text());
            }
          }
        } else if (edit.id == kLivePaintGap || edit.id == kLivePaintExpand) {
          if (!group.live_paint) return failure("Select a Live Fill group");
          const auto* number = std::get_if<double>(&edit.value);
          if (!number) return failure("Live Fill property requires a number");
          auto& value = edit.id == kLivePaintGap ? group.live_paint->gap : group.live_paint->expand;
          value = edited_number(value, *number, edit.mode);
          if (!valid_live_paint(*group.live_paint)) return failure("Live Fill value is out of range");
        } else if (edit.id.starts_with("perspective.")) {
          if (!group.perspective) return failure("Select a Perspective Grid, Plane or Linked Face Group");
          if (candidate.effective_lock(id, LockScope::transform)) return failure("Perspective object is locked");
          AnimationValue value;
          if (const auto* number = std::get_if<double>(&edit.value)) {
            const auto* spec = perspective_number(edit.id);
            if (!spec) return failure("Perspective property requires a mode or Boolean");
            value = edited_number(group.perspective.value().*spec->member, *number, edit.mode);
          } else if (const auto* flag = std::get_if<bool>(&edit.value)) value = *flag;
          else if (const auto* text_value = std::get_if<std::string>(&edit.value)) value = *text_value;
          else return failure("Unsupported perspective value");
          if (!set_perspective_value(*group.perspective, edit.id, value)) return failure("Invalid perspective value");
        } else if (edit.id.starts_with("recording.")) {
          if (!group.recording) return failure("Select a recording overlay");
          if (auto* flag=recording_boolean(*group.recording,edit.id)) {
            const auto* value=std::get_if<bool>(&edit.value);
            if (!value) return failure("Recording property requires a Boolean");
            *flag=*value;
          } else {
            const auto* number = std::get_if<double>(&edit.value);
            auto* value = recording_parameter(*group.recording, edit.id);
            if (!number || !value || !is_finite(*number)) return failure("Recording property requires a finite number");
            *value = edited_number(*value, *number, edit.mode);
          }
          if (!valid_recording_overlay(*group.recording)) return failure("Recording parameter is out of range");
        } else if (edit.id == "filter_layer.reach") {
          const auto next = edited_procedural_animation_value(AnimationValue{group.filter_layer_reach}, edit);
          if (!group.filter_layer || !next || !std::holds_alternative<std::int64_t>(*next) ||
              std::get<std::int64_t>(*next) < -1 || std::get<std::int64_t>(*next) > 9999)
            return failure("FX layer Reach requires an integer from -1 (All) to 9999");
          group.filter_layer_reach = std::get<std::int64_t>(*next);
        } else if (edit.id == "filter_layer.application") {
          const auto* value = std::get_if<std::string>(&edit.value);
          const auto mode = value ? parse_filter_layer_application(*value) : std::nullopt;
          if (!group.filter_layer || !mode)
            return failure("FX layer Application requires combined or per-object");
          const auto* track = candidate.find_container_animation_track(id, edit.id);
          if (track ? track->enabled : timeline_.auto_key) {
            if (!animation_component_editable(candidate, {id, edit.id}))
              return failure("FX layer Application animation is locked");
            blend_keys.push_back({{}, id, edit.id, *value});
          } else {
            group.filter_layer = *mode;
          }
        } else if (transform_property(edit.id)) {
          const auto *value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value))
            return failure(edit.id + " requires a finite numeric value");
          double *target =
              edit.id == kTransformPositionX   ? &group.transform.position.x
              : edit.id == kTransformPositionY ? &group.transform.position.y
              : edit.id == kTransformRotation  ? &group.transform.rotation
              : edit.id == kTransformScaleX    ? &group.transform.scale.x
              : edit.id == kTransformScaleY    ? &group.transform.scale.y
              : edit.id == kTransformOriginX   ? &group.transform.origin.x
                                               : &group.transform.origin.y;
          *target = edited_number(*target, *value, edit.mode);
          group.transform.affine.reset();
        } else if (edit.id == kNodeEnabled) {
          const auto *value = std::get_if<bool>(&edit.value);
          if (!value)
            return failure("group enabled state requires a boolean value");
          group.enabled = *value;
        } else {
          const auto *value = std::get_if<Visibility>(&edit.value);
          if (!value)
            return failure("visibility requires a tri-state value");
          group.visibility = *value;
        }
        if (!candidate.replace_group(id, std::move(group)))
          return failure("group edit failed atomically");
      } else if (const auto *text_source = candidate.find_text(id)) {
        auto text_copy = *text_source;
        const bool rich_selection =
            session_.text_edit && session_.text_edit->owner == id &&
            session_.text_edit->selection_start() < session_.text_edit->selection_end() &&
            rich_text_property(edit.id);
        if (text_typography_property(edit.id)) {
#include "text_typography_edit.inc"
        } else if (rich_selection) {
          const auto result =
              apply_rich_text_edit(text_copy, base_paint(candidate, id).fill.color, session_.text_edit->selection_start(),
                                   session_.text_edit->selection_end(), edit);
          if (!result.ok)
            return result;
        } else if (transform_property(edit.id)) {
          const auto *value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value))
            return failure(edit.id + " requires a finite numeric value");
          double *target =
              edit.id == kTransformPositionX   ? &text_copy.transform.position.x
              : edit.id == kTransformPositionY ? &text_copy.transform.position.y
              : edit.id == kTransformRotation  ? &text_copy.transform.rotation
              : edit.id == kTransformScaleX    ? &text_copy.transform.scale.x
              : edit.id == kTransformScaleY    ? &text_copy.transform.scale.y
              : edit.id == kTransformOriginX   ? &text_copy.transform.origin.x
                                               : &text_copy.transform.origin.y;
          *target = edited_number(*target, *value, edit.mode);
          text_copy.transform.affine.reset();
        } else if (edit.id == kNodeEnabled) {
          const auto *value = std::get_if<bool>(&edit.value);
          if (!value)
            return failure("text enabled state requires a boolean value");
          text_copy.enabled = *value;
        } else if (edit.id == kNodeVisibility) {
          const auto *value = std::get_if<Visibility>(&edit.value);
          if (!value)
            return failure("visibility requires a tri-state value");
          text_copy.visibility = *value;
        } else if (edit.id == kTextPathReference) {
          const auto* value = std::get_if<std::string>(&edit.value);
          const Uuid source_id{value ? *value : std::string{}};
          const auto* source_path = value ? candidate.find_path(source_id) : nullptr;
          const bool source_shape = value &&
              (candidate.find_primitive(source_id));
          if (!value || !text_copy.path_binding || (!source_path && !source_shape))
            return failure(
                "Artistic Text curve must identify a Curve or parametric shape");
          text_copy.path_binding->path = source_id;
          if ((source_path && text_copy.path_binding->contour >=
                                  source_path->contours.size()) || source_shape)
            text_copy.path_binding->contour = 0;
        } else if (edit.id == kTextPathFlipDirection ||
                   edit.id == kTextPathDeform) {
          const auto* value = std::get_if<bool>(&edit.value);
          if (!value || !text_copy.path_binding)
            return failure("Artistic Text option requires a bound Text node");
          (edit.id == kTextPathFlipDirection
               ? text_copy.path_binding->flip_direction
               : text_copy.path_binding->deform) = *value;
        } else if (edit.id == kTextContent) {
          const auto* value = std::get_if<std::string>(&edit.value);
          if (!value) return failure("Text requires a string");
          if (session_.text_edit && session_.text_edit->owner == id)
            return failure("Finish editing the text on the canvas before changing its Text field");
          if (!edit_text_content(text_copy, *value)) return failure("Text must be valid UTF-8");
        } else if (edit.id == kTextDrawOrder) {
          const auto* value = std::get_if<std::string>(&edit.value);
          const auto order = value ? parse_generated_draw_order(*value) : std::nullopt;
          if (!order) return failure("Text draw order is invalid");
          text_copy.draw_order = *order;
        } else if (edit.id == kTextFieldDecimals) {
          const auto* value = std::get_if<std::string>(&edit.value);
          const auto decimals = value ? parse_text_field_decimals(*value) : std::nullopt;
          if (!decimals) return failure("Decimals must be auto or 0 to 6");
          text_copy.field_decimals = *decimals;
        } else if (edit.id == kTextFieldDecimalSign) {
          const auto* value = std::get_if<std::string>(&edit.value);
          const auto sign = value ? parse_text_field_decimal_sign(*value) : std::nullopt;
          if (!sign) return failure("Decimal sign must be point or comma");
          text_copy.field_decimal_sign = *sign;
        } else if (edit.id == kTextDrawOrderSeed) {
          const auto seed = edited_draw_order_seed(text_copy.draw_order_seed, edit);
          if (!seed) return failure("Text Order Seed must be an integer from 0 to 2147483647");
          text_copy.draw_order_seed = *seed;
        } else if (edit.id == kTextAlignment) {
          const auto *value = std::get_if<TextAlignment>(&edit.value);
          if (!value)
            return failure("alignment requires a text alignment value");
          text_copy.alignment = *value;
        } else if (edit.id == kTextFontFamily || edit.id == kTextFontStyle) {
          const auto *value = std::get_if<std::string>(&edit.value);
          if (!value || value->empty())
            return failure("font family/style requires text");
          (edit.id == kTextFontFamily ? text_copy.font.family : text_copy.font.style) =
              *value;
        } else if (numeric_property(edit.id)) {
          const auto *value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value))
            return failure(edit.id + " requires a finite numeric value");
          if (edit.id == kTextSize)
            text_copy.size = edited_number(text_copy.size, *value, edit.mode);
          else if (edit.id == kTextFrameWidth || edit.id == kTextFrameHeight) {
            double &extent = edit.id == kTextFrameWidth ? text_copy.frame_width
                                                        : text_copy.frame_height;
            extent = edited_number(extent, *value, edit.mode);
            if (text_copy.layout_mode != TextLayoutMode::area || extent <= 0.0)
              return failure("area text frame dimensions must remain positive");
          } else if (edit.id == kTextPathContour) {
            if (!text_copy.path_binding)
              return failure("Artistic Text contour requires a bound Text node");
            const double next = edited_number(
                static_cast<double>(text_copy.path_binding->contour), *value,
                edit.mode);
            const auto* path = candidate.find_path(text_copy.path_binding->path);
            const bool parametric =
                candidate.find_primitive(text_copy.path_binding->path);
            if (next < 0.0 || std::floor(next) != next ||
                (path && next >= static_cast<double>(path->contours.size())) ||
                (!path && (!parametric || next != 0.0)))
              return failure("Artistic Text contour is outside the curve source");
            text_copy.path_binding->contour = static_cast<std::size_t>(next);
          } else if (edit.id == kTextPathStart || edit.id == kTextPathEnd ||
                     edit.id == kTextPathNormalOffset) {
            if (!text_copy.path_binding)
              return failure("Artistic Text placement requires a bound Text node");
            double* target = edit.id == kTextPathStart
                ? &text_copy.path_binding->start
                : edit.id == kTextPathEnd ? &text_copy.path_binding->end
                                          : &text_copy.path_binding->normal_offset;
            *target = edited_number(*target, *value, edit.mode);
            if ((edit.id == kTextPathStart || edit.id == kTextPathEnd) &&
                (*target < 0.0 || *target > 1.0 ||
                 std::abs(text_copy.path_binding->start -
                          text_copy.path_binding->end) <= 1.0e-9))
              return failure(
                  "Artistic Text range endpoints must be distinct values in 0..1");
          } else if (edit.id == kTextTracking)
            text_copy.tracking = edited_number(text_copy.tracking, *value, edit.mode);
          else if (edit.id == kTextLeading)
            text_copy.leading = edited_number(text_copy.leading, *value, edit.mode);
          else if (edit.id == kTextFontWeight) {
            const auto next =
                edited_number(text_copy.font.weight, *value, edit.mode);
            if (next < 1.0 || next > 1000.0)
              return failure("font weight must be 1..1000");
            text_copy.font.weight = static_cast<std::uint16_t>(std::round(next));
          } else if (edit.id == kTextFontStretch) {
            const auto next =
                edited_number(text_copy.font.stretch, *value, edit.mode);
            if (next < 1.0 || next > 1000.0)
              return failure("font stretch must be 1..1000");
            text_copy.font.stretch = static_cast<std::uint16_t>(std::round(next));
          }
        } else
          return failure("unknown text property identifier: " + edit.id);
        if (!candidate.replace_text(id, std::move(text_copy)))
          return failure("text edit failed atomically");
      } else if (const auto *bend_source = candidate.find_bend(id)) {
        auto bend = *bend_source;
        if (transform_property(edit.id)) {
          const auto *value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value))
            return failure(edit.id + " requires a finite numeric value");
          double *target =
              edit.id == kTransformPositionX   ? &bend.transform.position.x
              : edit.id == kTransformPositionY ? &bend.transform.position.y
              : edit.id == kTransformRotation  ? &bend.transform.rotation
              : edit.id == kTransformScaleX    ? &bend.transform.scale.x
              : edit.id == kTransformScaleY    ? &bend.transform.scale.y
              : edit.id == kTransformOriginX   ? &bend.transform.origin.x
                                               : &bend.transform.origin.y;
          *target = edited_number(*target, *value, edit.mode);
          bend.transform.affine.reset();
        } else if (std::ranges::find(kEnvelopeCornerProperties, edit.id) !=
                   kEnvelopeCornerProperties.end()) {
          const auto *value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value))
            return failure("Envelope corner requires a finite number");
          const auto property = static_cast<std::size_t>(
              std::ranges::find(kEnvelopeCornerProperties, edit.id) -
              kEnvelopeCornerProperties.begin());
          double &component = property % 2 == 0
                                  ? bend.envelope_corners[property / 2].x
                                  : bend.envelope_corners[property / 2].y;
          component = edited_number(component, *value, edit.mode);
        } else if (edit.id == kWarpColumns || edit.id == kWarpRows) {
          const auto *value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value))
            return failure("Grid Warp size requires a finite integer");
          const double current =
              edit.id == kWarpColumns ? bend.grid_columns : bend.grid_rows;
          const double next = edited_number(current, *value, edit.mode);
          if (next < 2.0 || next > 16.0 || std::floor(next) != next)
            return failure(
                "Grid Warp rows and columns must be integers from 2 to 16");
          const auto columns = edit.id == kWarpColumns
                                   ? static_cast<std::uint32_t>(next)
                                   : bend.grid_columns;
          const auto rows = edit.id == kWarpRows
                                ? static_cast<std::uint32_t>(next)
                                : bend.grid_rows;
          auto knots = make_identity_grid_warp(columns, rows);
          for (std::uint32_t row = 0; row < std::min(rows, bend.grid_rows);
               ++row)
            for (std::uint32_t column = 0;
                 column < std::min(columns, bend.grid_columns); ++column)
              knots[static_cast<std::size_t>(row) * columns + column] =
                  bend.grid_knots[static_cast<std::size_t>(row) *
                                      bend.grid_columns +
                                  column];
          bend.grid_columns = columns;
          bend.grid_rows = rows;
          bend.grid_knots = std::move(knots);
        } else if (edit.id == kPerspectiveHorizontal ||
                   edit.id == kPerspectiveVertical ||
                   edit.id == kNoiseStrength || edit.id == kNoiseOffset ||
                   edit.id == kNoiseAngle || edit.id == kNoiseIterations ||
                   edit.id == kSplineOffset ||
                   edit.id == kSplineScale || edit.id == kSplineRotation ||
                   edit.id == kSplineNormalOffset || edit.id == kCurlOffset ||
                   edit.id == kCurlCoil || edit.id == kRadialCenterX ||
                   edit.id == kRadialCenterY || edit.id == kRadialRadius) {
          const auto *value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value))
            return failure(edit.id + " requires a finite number");
          if (edit.id == kNoiseIterations) {
            const double next = edited_number(bend.noise_iterations, *value, edit.mode);
            if (next < 1.0 || next > 128.0 || std::floor(next) != next)
              return failure(edit.id + " requires an integer in range");
            bend.noise_iterations = static_cast<std::uint32_t>(next);
          } else {
            double *target =
                edit.id == kPerspectiveHorizontal ? &bend.perspective_horizontal
                : edit.id == kPerspectiveVertical ? &bend.perspective_vertical
                : edit.id == kNoiseStrength       ? &bend.noise_strength
                : edit.id == kNoiseOffset         ? &bend.noise_offset
                : edit.id == kNoiseAngle          ? &bend.noise_direction
                : edit.id == kSplineOffset        ? &bend.spline_offset
                 : edit.id == kSplineScale         ? &bend.spline_scale
                 : edit.id == kSplineRotation      ? &bend.spline_rotation
                 : edit.id == kSplineNormalOffset  ? &bend.spline_normal_offset
                : edit.id == kCurlOffset          ? &bend.curl_offset
                 : edit.id == kCurlCoil            ? &bend.curl_coil
                : edit.id == kRadialCenterX       ? &bend.radial_center.x
                : edit.id == kRadialCenterY       ? &bend.radial_center.y
                                                  : &bend.radial_radius;
            *target = edited_number(*target, *value, edit.mode);
          }
        } else if (edit.id == kSplineFitMode) {
          const auto* value = std::get_if<std::string>(&edit.value);
          const auto parsed = value ? parse_spline_fit_mode(*value) : std::nullopt;
          if (!parsed) return failure("Spline size mode is invalid");
          bend.spline_fit = *parsed;
        } else if (edit.id == kSplineBoundaryMode) {
          const auto* value = std::get_if<std::string>(&edit.value);
          const auto parsed = value ? parse_spline_boundary_mode(*value) : std::nullopt;
          if (!parsed) return failure("Spline start/end mode is invalid");
          bend.spline_boundary = *parsed;
        } else if (edit.id == kEnvelopeCoordinateMode) {
          const auto* value = std::get_if<std::string>(&edit.value);
          const auto parsed = value ? parse_envelope_coordinate_mode(*value) : std::nullopt;
          if (!parsed) return failure("Envelope coordinate mode is invalid");
          bend.envelope_coordinate_mode = *parsed;
        } else if (edit.id == kEnvelopeInterpolation) {
          const auto* value = std::get_if<std::string>(&edit.value);
          const auto parsed = value ? parse_envelope_interpolation(*value) : std::nullopt;
          if (!parsed) return failure("Envelope interpolation is invalid");
          bend.envelope_interpolation = *parsed;
        } else if (edit.id == kNoiseDirection) {
          const auto *value = std::get_if<std::string>(&edit.value);
          if (!value)
            return failure("Noise choice is invalid");
          const auto parsed = parse_noise_direction(*value);
          if (!parsed) return failure("Noise direction is invalid");
          bend.noise_direction_mode = *parsed;
        } else if (edit.id == kCurlDistribution) {
          const auto *value = std::get_if<std::string>(&edit.value);
          const auto distribution =
              value ? parse_range_distribution(*value) : std::nullopt;
          if (!distribution)
            return failure("Curl distribution is invalid");
          bend.curl_distribution = *distribution;
        } else if (edit.id == kSplineReference ||
                   edit.id == kSplineRailReference) {
          const auto *value = std::get_if<std::string>(&edit.value);
          if (!value)
            return failure(
                "Spline reference requires a Curve UUID or empty text");
          std::optional<Uuid> reference;
          if (!value->empty()) {
            reference = Uuid{*value};
            if (!valid_procedural_reference(candidate, bend.id, procedural_reference_rule(edit.id), *value))
              return failure(
                  "Spline reference must identify an independent evaluated curve");
          }
          (edit.id == kSplineReference ? bend.spline : bend.rail) =
              std::move(reference);
        } else if (edit.id == kSplineOrient || edit.id == kSplineReverse ||
                   edit.id == kSplineStretchToRail || edit.id == kSplineAlignBaseline ||
                   edit.id == kCurlStartEnabled || edit.id == kCurlEndEnabled ||
                   edit.id == kCurlStartFlip || edit.id == kCurlEndFlip) {
          const auto *value = std::get_if<bool>(&edit.value);
          if (!value)
            return failure(edit.id + " requires a Boolean value");
          bool *target = edit.id == kSplineOrient       ? &bend.spline_orient
                         : edit.id == kSplineReverse    ? &bend.spline_reverse
                         : edit.id == kSplineStretchToRail ? &bend.spline_stretch_to_rail
                         : edit.id == kSplineAlignBaseline ? &bend.spline_align_baseline
                         : edit.id == kCurlStartEnabled ? &bend.curl_start
                         : edit.id == kCurlEndEnabled   ? &bend.curl_end
                         : edit.id == kCurlStartFlip    ? &bend.curl_start_flip
                                                        : &bend.curl_end_flip;
          *target = *value;
        } else if (edit.id == kBendStrength || edit.id == kBendStart ||
                   edit.id == kBendEnd || edit.id == kBendWidth ||
                   edit.id == kBendHeight || edit.id == kDeformerAmplitude ||
                   edit.id == kDeformerFrequency || edit.id == kDeformerPhase ||
                   edit.id == kDeformerAmount) {
          const auto *value = std::get_if<double>(&edit.value);
          if (!value || !is_finite(*value)) {
            return failure(edit.id + " requires a finite numeric value");
          }
          double *target = edit.id == kBendStrength        ? &bend.strength
                           : edit.id == kBendStart         ? &bend.start
                           : edit.id == kBendEnd           ? &bend.end
                           : edit.id == kBendWidth         ? &bend.width
                           : edit.id == kBendHeight        ? &bend.height
                           : edit.id == kDeformerAmplitude ? &bend.amplitude
                           : edit.id == kDeformerFrequency ? &bend.frequency
                           : edit.id == kDeformerPhase     ? &bend.phase
                                                           : &bend.amount;
          *target = edited_number(*target, *value, edit.mode);
          if (!is_finite(*target))
            return failure("relative Bend edit overflowed");
          if ((edit.id == kBendStart || edit.id == kBendEnd) &&
              (*target < 0.0 || *target > 1.0)) {
            return failure("Bend limits must be normalized to 0..1");
          }
          if ((edit.id == kBendWidth || edit.id == kBendHeight) &&
              *target <= 0.0) {
            return failure("deformer cage dimensions must remain positive");
          }
          if (edit.id == kDeformerFrequency && *target < 0.0) {
            return failure("deformer frequency must be non-negative");
          }
        } else if (edit.id == kDeformerSpaceMode) {
          const auto *value = std::get_if<std::string>(&edit.value);
          const auto mode = value ? parse_deformer_space_mode(*value)
                                  : std::nullopt;
          if (!mode)
            return failure("deformer.space-mode requires field-2d or along-curve");
          if (*mode == DeformerSpaceMode::along_curve &&
              deformer_targets_material(bend.targets))
            return failure("Along Curve deformation cannot target material; "
                           "set Targets to Geometry first");
          bend.space_mode = *mode;
        } else if (edit.id == kDeformerTargets) {
          const auto *value = std::get_if<std::string>(&edit.value);
          const auto parsed_targets = value ? parse_deformer_targets(*value)
                                     : std::nullopt;
          if (!parsed_targets)
            return failure("deformer.targets requires geometry, material, or "
                           "geometry-and-material");
          if (deformer_targets_material(*parsed_targets) &&
              (!deformer_has_material_point_map(bend) ||
               (bend.kind == DeformerKind::spline &&
                (!bend.spline || !is_curve_reference_source(candidate, *bend.spline))))) {
            return failure(bend.kind == DeformerKind::spline
                ? "Spline Warp material targeting requires a resolved Curve reference"
                : std::string(deformer_material_mapping_reason(bend)));
          }
          bend.targets = *parsed_targets;
        } else if (edit.id == kBendAxis) {
          const auto *value = std::get_if<std::string>(&edit.value);
          const auto axis = value ? parse_bend_axis(*value) : std::nullopt;
          if (!axis)
            return failure("Bend axis must be horizontal or vertical");
          bend.axis = *axis;
        } else if (edit.id == kBendMode) {
          const auto *value = std::get_if<std::string>(&edit.value);
          const auto mode = value ? parse_bend_mode(*value) : std::nullopt;
          if (!mode)
            return failure("Bend mode must be limited or unlimited");
          bend.mode = *mode;
        } else if (edit.id == kNodeEnabled) {
          const auto *value = std::get_if<bool>(&edit.value);
          if (!value)
            return failure("Bend enabled state requires a Boolean value");
          bend.enabled = *value;
        } else if (edit.id == kNodeVisibility) {
          const auto *value = std::get_if<Visibility>(&edit.value);
          if (!value)
            return failure("visibility requires a tri-state value");
          bend.visibility = *value;
        } else
          return failure("unknown Bend property identifier: " + edit.id);
        if (bend.start > bend.end)
          return failure("deformer start must not exceed end");
        if (!valid_scalar_noise_settings(bend.noise))
          return failure("invalid Noise settings");
        if (std::abs(bend.noise_strength) > 1000000.0)
          return failure("Noise strength is out of range");
        if (bend.noise_offset < -0.5 || bend.noise_offset > 0.5)
          return failure("Noise offset must be -0.5..0.5");
        if (std::abs(bend.curl_offset) > 256.0)
          return failure("Curl offset must be -256..256");
        if (bend.curl_coil < 0.0 || bend.curl_coil > 1.0)
          return failure("Curl coil must be 0..1");
        if (bend.radial_radius <= 0.0)
          return failure("Bulge / Pinch radius must be positive");
        if (!candidate.replace_bend(id, std::move(bend))) {
          return failure("Bend edit failed atomically");
        }
#include "property_editor_geometry_node_edits.inc"
