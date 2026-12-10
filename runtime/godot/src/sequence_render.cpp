#include "sequence_render.hpp"

namespace vecto_godot {

std::uint32_t sequence_page(const vecto_runtime::Character& character, const vecto_runtime::AttachmentRecord& attachment) {
    const vecto_runtime::SequenceRecord sequence = character.sequence(attachment.data);
    for (std::uint32_t frame = 0; frame < sequence.frame_count; ++frame) {
        const std::uint32_t region = character.sequence_frame(sequence.first_frame + frame).region;
        if (region != vecto_runtime::kNone) {
            return character.region(region).page;
        }
    }
    return vecto_runtime::kNone;
}

}  // namespace vecto_godot
