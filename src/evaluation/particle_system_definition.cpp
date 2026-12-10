#include "particle_source_sampler.hpp"
#include "particle_source_dependencies.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/attachment.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/proof_setup.hpp"
#include "vecto/core/swatch.hpp"
#include "vecto/core/document_change_log.hpp"
#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>

namespace vecto::core {
namespace {
using particle_cache_detail::Dependencies;
using particle_cache_detail::live_property;
constexpr Color key_color{255,255,255,255};

bool appearance_property(const Document& document,const Uuid& owner,std::string_view property) {
  if(live_property(document,owner,property))return true;
  // Material/effect parameters cannot change captured canonical paths. Paint
  // consumers opt out of this normalization through Dependencies::paint.
  return property.starts_with("effect.")||
      (property.starts_with("appearance.entry.")&&
       (property.find(".material.")!=std::string_view::npos||property.find(".gradient.")!=std::string_view::npos||
        property.find(".path_gradient.")!=std::string_view::npos));
}
template<class T> void normalize_objects(Document& key,const Dependencies& dependencies) {
  key.mutable_for_each<T>([&](T& object) {
    const auto graphs=dependencies.graphs.find(object.id.text());
    object.node_graphs=graphs==dependencies.graphs.end()?std::vector<NodeGraphTag>{}:graphs->second;
    object.locks={};
    if constexpr(requires {object.particles;})
      if(object.field_assignments.empty()&&(!dependencies.painted(object.id)||dependencies.live_particle(object.id))) {
        auto& p=object.particles;p.opacity=1;p.color=key_color;p.orientation=ParticleOrientation::world;
      }
    if(dependencies.painted(object.id))return;
    object.opacity=1;
    if constexpr(requires {object.primary_fill;}) {
      object.primary_fill.color=key_color;object.secondary_fill.color=key_color;object.tertiary_fill.color=key_color;
    }
    if constexpr(requires {object.cloner_opacity;}){object.cloner_opacity=1;object.cloner_color=key_color;}
    if constexpr(requires {object.spans;}) {
      for(auto& span:object.spans)span.style.color.reset();
      object.spans=normalize_text_spans(std::move(object.spans),object);
    }
    if constexpr(requires {object.points;})for(auto& point:object.points) {
      point.color=key_color;point.opacity=1;point.hue=point.saturation=point.lightness=0;
    }
    if constexpr(requires {object.display_color;})object.display_color=key_color;
    if constexpr(requires {object.channels;}) {
      object.channels.opacity=0;object.channels.hue=0;object.channels.saturation=0;object.channels.lightness=0;
      object.fields=particle_cache_detail::motion_fields(dependencies.document,object.id,object.fields);
    }
    if constexpr(requires {object.camera;})
      if(object.camera&&!(dependencies.usage(object.id)&Dependencies::branch))object.camera=CameraIntent{};
  });
}

void normalize_entries(std::vector<AppearanceEntry>& entries) {
  for(auto& entry:entries) {
    entry.color=key_color;entry.opacity=1;entry.material={};entry.path_length_material.reset();
    for(auto& shape:entry.brush_art)shape.color=key_color;
  }
}
std::string dependency_source_key(const Document& authored,const PhysicsWorldIntent& world,const Dependencies& dependencies) {
  auto key=authored;
  std::vector<Uuid> erase;
  for(const auto& id:graph_objects(authored)) {
    key.mutable_object_of(id)->locks={};
    if(!dependencies.usage(id))erase.push_back(id);
  }
  key.mutable_for_each<ArtboardIntent>([](ArtboardIntent& board){board.locks={};board.output_camera.reset();});
  if(!erase.empty()&&!key.erase_nodes(erase))throw std::runtime_error("Particle source dependency closure could not be retained");
  for(const auto& board:authored.artboards())if(!dependencies.usage(board.id)&&!key.erase_artboard(board.id))
    throw std::runtime_error("Particle source artboard closure could not be retained");
  // Structural deletion drops group-owned tracks too; the projection restores them so
  // required group defaults retain their complete authored animation identity.
  if(!authored.raw_only_animation_tracks().empty())key.mutable_animation_tracks()=authored.raw_only_animation_tracks();
  // Value-owned intent is normalized, never the immutable full worker snapshot.
  normalize_objects<TextIntent>(key,dependencies);
  normalize_objects<GroupIntent>(key,dependencies);normalize_objects<InstanceIntent>(key,dependencies);
  normalize_objects<BendIntent>(key,dependencies);normalize_objects<BooleanIntent>(key,dependencies);
  normalize_objects<BlendIntent>(key,dependencies);normalize_objects<GenerateModifierIntent>(key,dependencies);
  normalize_objects<EffectorIntent>(key,dependencies);normalize_objects<FieldIntent>(key,dependencies);
  normalize_objects<PrimitiveIntent>(key,dependencies);normalize_objects<PathIntent>(key,dependencies);
  normalize_objects<PointCloudIntent>(key,dependencies);normalize_objects<PointGeneratorIntent>(key,dependencies);
  normalize_objects<ImageIntent>(key,dependencies);normalize_objects<PhysicsForceIntent>(key,dependencies);
  normalize_objects<PhysicsConstraintIntent>(key,dependencies);
  key.mutable_for_each<ObjectAppearanceIntent>([&](ObjectAppearanceIntent& appearance) {
    if(!dependencies.painted(appearance.owner))normalize_entries(appearance.base_entries);
  });
  key.mutable_for_each<StyleDefinitionIntent>([&](StyleDefinitionIntent& style) {
    if(!dependencies.painted(style.id)) {style.name="Style";normalize_entries(style.entries);style.effects.clear();}
  });
  auto& groups=key.mutable_node_groups();
  std::erase_if(groups,[&](const auto& group){return !dependencies.groups.contains(group.id.text());});
  for(auto& graph:groups)graph=dependencies.project_graph(graph.id,graph);
  // Retain swatches consumed as motion data or captured birth artwork, including
  // graph socket defaults; live particle tint never becomes template paint.
  auto& swatches=key.swatches.mutable_swatches();
  std::erase_if(swatches.links,[&](const auto& link){return !dependencies.paint_property_used(link.target);});
  std::erase_if(swatches.gradient_links,[&](const auto& link){return !dependencies.paint_property_used(link.target);});
  std::set<std::string> used_swatches;
  for(const auto& link:swatches.links)used_swatches.insert(link.swatch.text());
  for(const auto& link:swatches.gradient_links)used_swatches.insert(link.swatch.text());
  bool added=true;
  while(added){added=false;for(const auto& link:authored.swatches.swatches().links)
    if(used_swatches.contains(link.target.owner.text())&&used_swatches.insert(link.swatch.text()).second)added=true;}
  // Restore links between retained swatch resources after following their closure.
  for(const auto& link:authored.swatches.swatches().links)if(used_swatches.contains(link.target.owner.text())&&
      std::ranges::find(swatches.links,link)==swatches.links.end())swatches.links.push_back(link);
  std::erase_if(swatches.swatches,[&](const auto& swatch){return !used_swatches.contains(swatch.id.text());});
  swatches.groups.clear();swatches.recent.clear();
  for(auto& swatch:swatches.swatches){swatch.group={};swatch.name="Swatch";swatch.source.reset();}
  for(const auto& track:authored.raw_only_animation_tracks()) {
    if(track.property.starts_with(kNodeGraphPrefix)) {
      if(!dependencies.graph_track_used(track.owner,track.property))(void)key.delete_animation_track(track.id);
      continue;
    }
    const bool present=dependencies.usage(track.owner)||dependencies.styles.contains(track.owner.text())||
        dependencies.groups.contains(track.owner.text())||used_swatches.contains(track.owner.text());
    const auto* group=authored.find_group(track.owner);
    const bool camera_only=group&&group->camera&&!(dependencies.usage(track.owner)&Dependencies::branch)&&track.property.starts_with("camera.");
    if(!present||camera_only||(dependencies.live_particle(track.owner)&&particle_cache_detail::particle_live_property(track.property))||
        (!dependencies.painted(track.owner)&&!used_swatches.contains(track.owner.text())&&
        appearance_property(authored,track.owner,track.property))||
        !animatable_property_type(key,track.owner,track.property))
      (void)key.delete_animation_track(track.id);
  }
  key.mutable_for_each<ArtboardIntent>([](ArtboardIntent& board) {
    board.name="Artboard";board.output_camera.reset();board.output_preset={};board.background=key_color;
    board.transparent_background=true;board.transform={};
    if(!board.render_settings.empty()) {
      auto setting=board.render_settings.front();setting.name="Default";setting.inactive.reset();setting.request={};
      board.render_settings={std::move(setting)};
    }
  });
  key.color.mutable_proof_setup()={};
  if(const auto* saved=key.physics.physics_world(world.artboard);!saved||*saved!=world)
    if(!key.physics.set_physics_world(world))throw std::runtime_error("Particle source world could not be retained");
  // Unused attachment role names and UI swatch resources are not simulation inputs.
  auto& roles=key.attachments.mutable_attachment_roles();
  std::erase_if(roles,[&](const auto& role){return std::ranges::none_of(key.attachments.attachment_tags(),[&](const auto& tag){return tag.role==role.id;});});
  return DocumentCodec::encode(key);
}
}
std::string physics_graph_force_source_key(const Document& document,const PhysicsWorldIntent& world,std::stop_token stop) {
  return dependency_source_key(document,world,Dependencies{document,{},world,stop,false,true});
}
// A definition's dependency closure: what its motion and birth artwork keys project. While a
// closure stays equal and no node in it changed, both keys stay equal and the definition is reused.
struct ParticleDefinitionCache::Impl {
  struct Closure final {
    std::map<std::string,unsigned> objects;
    std::map<std::string,std::vector<NodeGraphTag>> graphs;
    std::set<std::string> groups,styles,paint_styles;
    std::map<Dependencies::GraphKey,Dependencies::GraphUse> graph_uses;
    explicit Closure(Dependencies&& value):objects(std::move(value.objects)),graphs(std::move(value.graphs)),
        groups(std::move(value.groups)),styles(std::move(value.styles)),paint_styles(std::move(value.paint_styles)),
        graph_uses(std::move(value.graph_uses)) {}
    [[nodiscard]] bool same(const Dependencies& value) const {
      return objects==value.objects&&graphs==value.graphs&&groups==value.groups&&styles==value.styles&&
          paint_styles==value.paint_styles&&graph_uses==value.graph_uses;
    }
    [[nodiscard]] bool contains(const Uuid& id) const {
      const auto& key=id.text();
      return objects.contains(key)||graphs.contains(key)||groups.contains(key)||styles.contains(key)||paint_styles.contains(key);
    }
  };
  struct System final {
    ParticleSystemDefinition definition;
    Closure motion,birth;
    // The source snapshot the sampler reads, and the part of its bytes this definition carries.
    std::shared_ptr<const Document> snapshot;
    std::size_t snapshot_bytes{},snapshot_charge{};
  };
  struct World final {
    std::string document;
    std::uint64_t revision{},structural_revision{};
    PhysicsWorldIntent world;
    std::vector<PhysicsWorldIntent> worlds;
    std::vector<System> systems;  // owner order
  };
  std::map<std::string,World> worlds;  // by artboard
};
ParticleDefinitionCache::ParticleDefinitionCache():impl_(std::make_unique<Impl>()) {}
ParticleDefinitionCache::~ParticleDefinitionCache()=default;

std::vector<ParticleSystemDefinition> compile_particle_systems(const Document& document,
    const PhysicsWorldIntent& world,std::string& diagnostic,std::stop_token stop,ParticleDefinitionCache* cache) {
  using Cache=ParticleDefinitionCache::Impl;
  std::vector<Uuid> owners;
  for(const auto& owner:document.generate_modifiers())if(owner.kind==GenerateModifierKind::particle_system) {
    const auto* board=document.owning_artboard(owner.id);
    if(board&&board->id==world.artboard)owners.push_back(owner.id);
  }
  if(cache&&owners.empty())cache->impl().worlds.erase(world.artboard.text());
  if(owners.empty())return {};
  if(stop.stop_requested()){diagnostic="Particle definition preparation cancelled";return {};}
  try {
    std::ranges::sort(owners,{},&Uuid::text);
    // Earlier definitions compare only under the same document, worlds and hierarchy, and only
    // while the change log names the nodes of every change since (unattributed changes rebuild).
    const Cache::World* previous{};
    std::optional<RevisionChanges> changes;
    if(cache)if(const auto found=cache->impl().worlds.find(world.artboard.text());found!=cache->impl().worlds.end()) {
      const auto& entry=found->second;
      if(entry.document==document.id().text()&&entry.structural_revision==document.structural_revision()&&
          entry.world==world&&entry.worlds==document.physics.physics_worlds()&&
          std::ranges::equal(entry.systems,owners,{},[](const Cache::System& system){return system.definition.owner;}))
        if(changes=document.changes_since(entry.revision);changes&&!changes->unattributed)previous=&entry;
    }
    Cache::World next{document.id().text(),document.mutation_revision(),document.structural_revision(),world,
        document.physics.physics_worlds(),{}};
    std::vector<ParticleSystemDefinition> result;
    std::vector<std::size_t> rebuilt;
    std::shared_ptr<const Document> snapshot;
    std::size_t bytes{},retained{};
    const auto charge=[&](std::size_t extra,const char* message) {
      if(extra>kPhysicsDefinitionBudgetBytes-retained)throw std::runtime_error(message);
      retained+=extra;
    };
    for(const auto& owner:owners) {
      if(stop.stop_requested()){diagnostic="Particle definition preparation cancelled";return {};}
      Dependencies motion{document,owner,world,stop},birth{document,owner,world,stop,true};
      const auto* old=previous?&previous->systems[result.size()]:nullptr;
      if(old&&old->motion.same(motion)&&old->birth.same(birth)&&std::ranges::none_of(changes->nodes,[&](const Uuid& id) {
          return old->motion.contains(id)||old->birth.contains(id);})) {
        charge(old->definition.retained_bytes,"Particle source keys exceed the shared simulation budget");
        next.systems.push_back(*old);result.push_back(old->definition);
        continue;
      }
      if(!snapshot) {
        // Accounting still covers the FULL immutable snapshot, not the smaller keys.
        const auto snapshot_size=DocumentCodec::encode(document).size();
        if(snapshot_size>kPhysicsDefinitionBudgetBytes/8)throw std::runtime_error("Particle source intent exceeds the shared simulation budget");
        bytes=snapshot_size*8;charge(bytes,"Particle source intent exceeds the shared simulation budget");
        snapshot=std::make_shared<const Document>(document);
      }
      auto encoded=std::make_shared<const std::string>(dependency_source_key(document,world,motion));
      charge(encoded->size(),"Particle source keys exceed the shared simulation budget");
      auto artwork=std::make_shared<const std::string>(dependency_source_key(document,world,birth));
      charge(artwork->size(),"Particle birth artwork keys exceed the shared simulation budget");
      ParticleSystemDefinition definition;definition.owner=owner;definition.source_key=encoded;
      definition.birth_appearance_key=artwork;
      definition.retained_bytes=encoded->size()+artwork->size();
      definition.make_sampler=[snapshot,world,owner] {
        auto source=std::make_shared<ParticleSourceSampler>(snapshot,world,owner);
        return ParticleTickSampler{[source](double frame,std::stop_token token){return source->sample(frame,token);}};
      };
      rebuilt.push_back(result.size());
      next.systems.push_back({definition,Cache::Closure{std::move(motion)},Cache::Closure{std::move(birth)},snapshot,bytes,0});
      result.push_back(std::move(definition));
    }
    if(!rebuilt.empty()) {
      // Rebuilt definitions carry the new snapshot plus whatever part of a snapshot still held by
      // reused definitions is no longer charged, so every live snapshot stays charged in full.
      std::vector<const Document*> held;
      std::size_t live{},charged{};
      for(const auto& system:next.systems)if(system.snapshot!=snapshot) {
        charged+=system.snapshot_charge;
        if(std::ranges::find(held,system.snapshot.get())==held.end()){held.push_back(system.snapshot.get());live+=system.snapshot_bytes;}
      }
      const auto remainder=live>charged?live-charged:0;
      charge(remainder,"Particle source intent exceeds the shared simulation budget");
      const auto total=bytes+remainder;
      for(const auto index:rebuilt) {
        auto& system=next.systems[index];
        system.snapshot_charge=total/rebuilt.size()+(index==rebuilt.front()?total%rebuilt.size():0);
        system.definition.retained_bytes+=system.snapshot_charge;
        result[index].retained_bytes=system.definition.retained_bytes;
      }
    }
    if(cache)cache->impl().worlds.insert_or_assign(world.artboard.text(),std::move(next));
    return result;
  } catch(const std::exception& error) {
    if(cache)cache->impl().worlds.erase(world.artboard.text());
    diagnostic=error.what();return {};
  }
}
} // namespace vecto::core
