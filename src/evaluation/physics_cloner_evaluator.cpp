#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/particle_physics.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/geometry/collision_proxy.hpp"
#include "vecto/core/attachment.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "physics_clone_occurrence.hpp"
#include "soft_body_compiler.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
namespace vecto::core {
void append_cloner_physics(const Document& authored,PhysicsDefinition& definition,std::string& warning,
    CollisionProxyCache* cache,std::stop_token stop) {
  const auto doc=sampled_document_at_frame(authored,definition.world.start_frame,0,{},true);
  const auto* board=doc->find_artboard(definition.world.artboard);if(!board)return;
  const auto boardInverse=inverse(affine_from(board->transform));if(!boardInverse)return;
  std::optional<Document> sourceDoc;RectangleEvaluator geometry;
  const EvaluatedScene* scene=nullptr;
  std::size_t definitionBytes{};
  for(const auto& body:definition.bodies)definitionBytes+=clone_body_bytes(body);
  std::set<std::string> diagnostics;
  const auto report=[&](std::string text){if(diagnostics.size()>=32||!diagnostics.insert(text).second)return;
    if(!warning.empty())warning+='\n';
    warning+=std::move(text);};
  for(const auto& tag:doc->physics.rigid_bodies()) {
    if(particle_physics_source(doc,tag.owner))continue;
    const auto* cloner=doc->find_generate_modifier(tag.owner);
    if(!cloner||cloner->kind!=GenerateModifierKind::cloner||!cloner->enabled||!tag.enabled||
        doc->owning_artboard(tag.owner)!=board)continue;
    auto error=physics_eligibility(doc,tag.owner);
    if(!error.empty()){report(cloner->name+": "+error);continue;}
    const auto tracks=fracture_tracks(authored,tag.owner);
    const bool breakable=tag.collision_shape!=CollisionShapeMode::soft_body&&(tag.fracture.enabled||tracks[kFractureEnabledSlot]);
    if(!scene) {
      sourceDoc=doc;
      // Viewport display is presentation, never a physics input.
      for(const auto& g:doc->generate_modifiers())if(g.kind==GenerateModifierKind::cloner) {
        auto copy=g;copy.cloner_viewport_display=ClonerViewportDisplay::full;
        (void)sourceDoc->replace_generate_modifier(copy.id,copy);
      }
      const auto result=geometry.evaluate(*sourceDoc,board->id);scene=result.scene;
      if(!scene){report("Cannot evaluate clone geometry");return;}
    }
    std::map<std::string,std::vector<const DrawItem*>> occurrences;
    for(const auto& item:scene->items)
      if(const auto* occurrence=physical_clone_occurrence(doc,item);occurrence&&occurrence->cloner==cloner->id)
        occurrences[occurrence->path].push_back(&item);
    struct Member {Uuid body,source;AffineTransform source_to_board;};
    std::map<std::string,std::map<std::uint32_t,Member>> populations;
    for(const auto& [path,items]:occurrences) {
      if(stop.stop_requested()){definition.bodies.clear();definition.hinges.clear();definition.soft_bodies.clear();return;}
      const auto* first=items.front();const auto& occurrence=*physical_clone_occurrence(doc,*first);
      const auto& root=occurrence.source;
      const auto rootWorld=doc->world_matrix(root);if(!rootWorld)continue;
      const auto rootInverse=inverse(*rootWorld);if(!rootInverse){report("Unresolved clone source");continue;}
      const auto rootMatrix=compose(*boardInverse,occurrence.source_to_world);
      if(tag.collision_shape==CollisionShapeMode::soft_body) {
        try {append_soft_cloner_occurrence(authored,tag,items,physical_clone_id(occurrence),rootMatrix,*boardInverse,definition,stop);}
        catch(const std::exception& e){report(e.what());}
        continue;
      }
      const auto sourceDelta=compose(rootMatrix,*rootInverse);
      CollisionBody body;body.intent=tag;body.intent.owner=physical_clone_id(occurrence);
      body.intent.id=body.intent.owner;body.cloner=cloner->id;body.occurrence=occurrence.index;body.occurrence_path=path;
      body.initial=rootMatrix;
      if(const auto* track=authored.find_raw_only_animation_track(cloner->id,"physics.gravity_scale");track&&track->enabled&&!track->keys.empty())body.gravity_track=*track;
      if(tag.mode==RigidBodyMode::kinematic)compile_clone_motion(authored,*first,occurrence,body);
      std::vector<CanonicalPath> regions,leaves;std::vector<std::string> keys;std::vector<const DrawItem*> geometrySources;
      for(std::size_t part=0;part<items.size();++part) {
        const auto* item=items[part];
        if(!item->path)continue;
        const bool repeated=std::ranges::any_of(geometrySources,[&](const auto* previous){return previous->source==item->source&&
            previous->world_matrix==item->world_matrix&&previous->path==item->path;});
        if(repeated&&!breakable)continue;
        auto item_path=*item->path;auto matrix=compose(*boardInverse,item->world_matrix);
        matrix.tx-=body.initial.tx;matrix.ty-=body.initial.ty;
        for(auto& e:item_path.elements) {
          const int n=e.verb==PathVerb::cubic?3:e.verb==PathVerb::quadratic?2:e.verb==PathVerb::close?0:1;
          for(int i=0;i<n;++i)e.points[i]=transform_point(matrix,e.points[i]);
        }
        item_path.bounds={};
        // Breakable clones replace each drawn part, keyed like the clone scene's parts.
        if(breakable){leaves.push_back(item_path);keys.push_back(body.intent.owner.text()+"/part/"+std::to_string(part));}
        if(repeated)continue;
        geometrySources.push_back(item);regions.push_back(std::move(item_path));
      }
      if(breakable)body.fracture=fracture_input(leaves,keys,tracks);
      std::string reason;
      if(cache) {if(!cache->build(body,regions,definition.world.units_per_meter,reason,stop)){report(reason);continue;}}
      else {
        auto proxy=geometry::build_collision_proxy(regions,tag.collision_tolerance,definition.world.units_per_meter,tag.collision_shape,stop);
        if(proxy.cancelled)return;
        if(!proxy.diagnostic.empty()){report(proxy.diagnostic);continue;}
        body.pieces=std::move(proxy.pieces);
      }
      definitionBytes+=clone_body_bytes(body)+(body.fracture.source?body.fracture.source->retained_bytes:0);
      // Shared world/session budget; no per-Cloner population or proxy quota.
      if(definitionBytes>kPhysicsDefinitionBudgetBytes) {
        report("Physics world exceeds the shared session memory budget");
        definition.bodies.clear();definition.hinges.clear();return;
      }
      const auto separator=path.rfind('/');
      populations[separator==std::string::npos?std::string{}:path.substr(0,separator+1)]
          .emplace(occurrence.index,Member{body.intent.owner,root,sourceDelta});
      definition.bodies.push_back(std::move(body));
    }
    for(const auto& rule:doc->physics.physics_constraints())if(rule.cloner==cloner->id&&rule.enabled) {
      bool enabled=true;for(auto parent=rule.parent;parent;parent=doc->parent_of(*parent))enabled&=doc->enabled_of(*parent).value_or(false);
      if(!enabled)continue;
      if(tag.mode!=RigidBodyMode::dynamic){report(rule.name+": connected clones must be Dynamic");continue;}
      if(!rule.outgoing_role||!rule.incoming_role){report(rule.name+": choose both attachment roles");continue;}
      const auto locate=[&](const Member& member,const Uuid& role)->std::optional<Point> {
        const AttachmentTag* found=nullptr;
        for(const auto& t:doc->attachments.attachment_tags())if(t.role==role) {
          auto cursor=std::optional{t.owner};
          while(cursor&&*cursor!=member.source)cursor=doc->parent_of(*cursor);
          if(!cursor)continue;
          if(found){report(rule.name+": duplicate attachment role on "+std::string(doc->name_of(member.source)));return {};}
          found=&t;
        }
        if(!found){report(rule.name+": attachment role missing on "+std::string(doc->name_of(member.source)));return {};}
        const auto matrix=doc->world_matrix(found->owner);if(!matrix)return {};
        const auto* object=doc->object_of(found->owner);
        return transform_point(compose(member.source_to_board,*matrix),object->transform.origin);
      };
      const auto add=[&](std::string suffix,std::optional<Uuid> a,std::optional<Uuid> b,Point pa,Point pb) {
        definition.hinges.push_back({Uuid{rule.id.text()+suffix},a,b,pa,pb,rule.limits_enabled,rule.collide_connected,rule.lower_angle,rule.upper_angle});
        auto& joint=definition.hinges.back();joint.source=rule.id;joint.settings=rule.settings;
        if(a)if(const auto body=std::ranges::find(definition.bodies,*a,[](const auto& value){return value.intent.owner;});body!=definition.bodies.end()) {
          const double angle=std::atan2(body->initial.b,body->initial.a);
          joint.settings.axis={std::cos(angle)*rule.settings.axis.x-std::sin(angle)*rule.settings.axis.y,
              std::sin(angle)*rule.settings.axis.x+std::cos(angle)*rule.settings.axis.y};
        }
        const double length=std::hypot(joint.settings.axis.x,joint.settings.axis.y);
        joint.settings.axis.x/=length;joint.settings.axis.y/=length;
        joint.settings.frequency=std::min(joint.settings.frequency,definition.world.tick_rate/4.0);
        joint.settings.angular_frequency=std::min(joint.settings.angular_frequency,definition.world.tick_rate/4.0);
      };
      for(const auto& [prefix,members]:populations) {
      for(auto it=members.begin();it!=members.end();++it) {
        if(rule.settings.kind==ConstraintKind::target_spring) {
          if(const auto p=locate(it->second,*rule.outgoing_role))add("/target/"+prefix+std::to_string(it->first),it->second.body,{},*p,*p);
          continue;
        }
        const auto next=std::next(it);if(next==members.end())break;
        if(next->first!=it->first+1)continue; // Never bridge over an invalid/missing occurrence.
        const auto a=locate(it->second,*rule.outgoing_role),b=locate(next->second,*rule.incoming_role);
        if(a&&b)add("/link/"+prefix+std::to_string(it->first),it->second.body,next->second.body,*a,*b);
      }
      if(rule.settings.kind==ConstraintKind::target_spring)continue;
      if(!members.empty()&&rule.pin_first)if(const auto p=locate(members.begin()->second,*rule.incoming_role))
        add("/first"+(prefix.empty()?std::string{}:"/"+prefix),{},members.begin()->second.body,*p,*p);
      if(!members.empty()&&rule.pin_last)if(const auto p=locate(members.rbegin()->second,*rule.outgoing_role))
        add("/last"+(prefix.empty()?std::string{}:"/"+prefix),members.rbegin()->second.body,{},*p,*p);
      }
    }
  }
}
}
