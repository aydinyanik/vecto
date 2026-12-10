#pragma once

#include "vecto/core/document_value_types.hpp"
#include "vecto/core/reaction_diffusion.hpp"

#include <future>
#include <memory>

namespace vecto::renderer {

// Transient controls of Live grid simulations (Reaction Diffusion, Lenia) on the canvas, keyed by
// effect. They are session state, not document intent: nothing here is undoable.
void set_reaction_diffusion_paused(const core::Uuid& effect, bool paused);
[[nodiscard]] bool reaction_diffusion_paused(const core::Uuid& effect);
// Discards the running state; the next canvas draw grows again from the source.
void restart_reaction_diffusion(const core::Uuid& effect);

using ReactionDiffusionCapture = std::shared_ptr<const core::ReactionDiffusionFrozen>;
// Freeze: the next canvas draw of the effect reads its running state back once and
// fulfils the future (null when it has nothing grown). Request a canvas redraw after.
[[nodiscard]] std::shared_future<ReactionDiffusionCapture> capture_reaction_diffusion(const core::Uuid& effect);

// True once after Pause, Play, Restart or a Freeze request: the canvas must draw again
// even though the evaluated scene is unchanged (presenters check it before reusing a frame).
[[nodiscard]] bool take_reaction_diffusion_redraw_request() noexcept;

} // namespace vecto::renderer
