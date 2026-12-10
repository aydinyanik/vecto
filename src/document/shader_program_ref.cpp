#include "vecto/core/shader_program_ref.hpp"

#include "vecto/core/shader_program.hpp"

namespace vecto::core {

bool operator==(const ShaderProgramRef& a, const ShaderProgramRef& b) noexcept {
    if (!a.program || !b.program) {
        return a.program == b.program;
    }
    return a.program == b.program || (a.program->structure_hash == b.program->structure_hash &&
                                      a.program->values_hash == b.program->values_hash &&
                                      a.program->words == b.program->words &&
                                      a.program->pool == b.program->pool &&
                                      a.program->textures == b.program->textures);
}

}  // namespace vecto::core
