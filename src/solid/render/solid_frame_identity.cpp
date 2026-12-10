#include "solid_frame_input.hpp"
#include "primary_composition.hpp"

namespace vecto::solid {
void bind_frame_identity(SolidFrameInput& input) {
  if (!input.identity && input.completion && input.completion->layer) {
    const auto& completion = *input.completion;
    input.identity = LayerRenderIdentity{{{{completion.session, *completion.layer}, input.generation,
        completion.retirement}, {}, 0}, input.film,
        {completion.program_revision, completion.artwork_revision, completion.prefix_revision, {}}};
  }
  if (!input.identity && input.primary_program)
    input.identity = LayerRenderIdentity{{{{0, input.primary_program->layer}, input.generation, 0}, {}, 0}, input.film, {}};
  if (!input.identity) return;
  auto& identity = *input.identity;
  identity.mapping = input.film;
  identity.film.scene.generation = input.generation;
  if (input.primary_region) {
    const auto& region = *input.primary_region;
    input.generation = region.generation;
    identity.film.scene = {{region.session, region.id.layer}, region.generation, region.retirement};
    identity.film.region = region.program ? primary_region_key(*region.program, region.id.ordinal) : region.key;
    identity.film.epoch = region.film_epoch;
    identity.composition = region.dependencies;
    identity.composition.program = region.program_revision;
    identity.composition.artwork = region.artwork_revision;
    identity.composition.prefix = region.prefix_revision;
  }
  auto completion = input.completion ? *input.completion : SolidFrameCompletion{};
  completion.identity = identity;
  completion.layer = identity.film.scene.layer.layer;
  completion.session = identity.film.scene.layer.session;
  completion.generation = identity.film.scene.generation;
  completion.retirement = identity.film.scene.retirement;
  completion.program_revision = identity.composition.program;
  completion.artwork_revision = identity.composition.artwork;
  completion.prefix_revision = identity.composition.prefix;
  if (input.primary_region) completion.region = input.primary_region->id;
  input.completion = std::make_shared<const SolidFrameCompletion>(std::move(completion));
}
}  // namespace vecto::solid
