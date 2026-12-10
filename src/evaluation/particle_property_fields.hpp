#pragma once
#include "effector_field_evaluator.hpp"
#include "point_field_source.hpp"
#include <set>

namespace vecto::core {
inline void prepare_particle_property_fields(const EvalContext& base, ParticleTickInput& input,
    std::shared_ptr<const Document> document, const PhysicsWorldIntent& world, const EvalContext::Points& points = {}) {
  const auto* owner=document->find_generate_modifier(input.owner);
  if (!owner || owner->field_assignments.empty()) return;
  const auto eval=base.with_points(points,input.owner);
  const auto* board=document->owning_artboard(input.owner);
  const auto board_inverse=board?inverse(affine_from(board->transform)):std::nullopt;
  if (!board_inverse) throw std::runtime_error("Particle Field artboard transform is singular");
  auto sampler=prepare_field_stack_sampler(eval,*document,*board_inverse,owner->field_assignments);
  if (!sampler) throw std::runtime_error("Particle Field source is unavailable or cyclic");
  if (input.settings.dimension==ParticleDimension::spatial && !sampler.spatial_warning.empty())
    throw std::runtime_error(sampler.spatial_warning);
  std::set<std::string> visited;
  const auto gather=[&](const auto& self,const std::vector<FieldAssignment>& layers)->void {
    for (const auto& layer:layers) if (layer.enabled && visited.insert(layer.field_id.text()).second) {
      const auto* field=document->find_field(layer.field_id);
      if (!field || !field->enabled) continue;
      if (field->kind==FieldKind::point && field->point_reference) {
        const auto* source=document->find_generate_modifier(*field->point_reference);
        if (source && source->kind==GenerateModifierKind::particle_system &&
            std::ranges::find(input.field_particle_sources,source->id)==input.field_particle_sources.end())
          input.field_particle_sources.push_back(source->id);
      }
      self(self,field->fields);
    }
  };
  gather(gather,owner->field_assignments);
  input.apply_fields=[document=std::move(document),sampler=std::move(sampler),world,sources=input.field_particle_sources,
                      owner=input.owner,settings=input.settings]
      (std::span<Particle> particles,double seconds,const ParticlePopulationResolver& resolve) {
    std::map<std::string,std::shared_ptr<const PointFieldIndex>,std::less<>> populations;
    for (const auto& source:sources) {
      const auto view=source==owner?std::optional{ParticlePopulationView{particles,world.origin,world.units_per_meter}}:
          resolve?resolve(source):std::nullopt;
      if (!view) throw std::runtime_error("Point Field particle source is unavailable in this simulation world");
      populations.emplace(source.text(),particle_field_points(view->particles,view->origin,view->units_per_meter));
    }
    const auto own=populations.find(owner.text());
    const auto* cloud=own==populations.end()?nullptr:own->second.get();
    const auto count=static_cast<std::uint32_t>(particles.size());
    for (std::uint32_t index=0;index<count;++index) {
      auto& particle=particles[index];
      auto before=particle;
      if (!before.mapped_color) before.color=modulate_color(before.color,settings.color);
      if (!before.mapped_opacity) before.opacity*=settings.opacity;
      particle.color=particle.unmapped_color;
      particle.opacity=particle.unmapped_opacity;
      particle.mapped_color=particle.mapped_opacity=false;
      const ParticleFieldSample context{before,cloud,seconds,world.origin,world.units_per_meter,&populations};
      SelectionSample sample; sample.particle=&context;
      const auto artboard_position=particle_field_position(before,world.origin,world.units_per_meter);
      const Point position{artboard_position.x,artboard_position.y};
      if (settings.dimension==ParticleDimension::spatial) sample.spatial_position=artboard_position;
      const auto stable=static_cast<std::uint32_t>(particle_random(particle.id,0,0x696e646578ULL)*4294967295.0);
      const FieldSampleIndex member{index,count};
      const auto size=sampler.evaluate(before.initial_scale,position,stable,sample,member,"particle.size");
      particle.scale=std::clamp(size.weighted(),0.0,1000000.0);
      const auto opacity=sampler.evaluate(before.initial_opacity,position,stable,sample,member,"particle.opacity");
      if (opacity.has_value || opacity.has_mask) {
        particle.opacity=std::clamp(opacity.weighted(),0.0,1.0); particle.mapped_opacity=true;
      }
      if (sampler.colors) {
        const auto color=sampler.colors(before.initial_color,position,stable,sample,member,"particle.color");
        if (color.has_value) {
          const auto weight=color.mask_weight();
          const auto base=color_in_space(before.initial_color,color.value.space);
          particle.color={base.red+(color.value.red-base.red)*weight,base.green+(color.value.green-base.green)*weight,
              base.blue+(color.value.blue-base.blue)*weight,base.alpha+(color.value.alpha-base.alpha)*weight,color.value.space};
          particle.mapped_color=true;
        }
      }
    }
  };
}
} // namespace vecto::core
