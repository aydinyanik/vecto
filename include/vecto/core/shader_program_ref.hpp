#pragma once
// A shared handle to a compiled Material program (shader_program.hpp), for headers that only carry
// one (resolved Materials, particle looks). Code that reads the program's words includes
// shader_program.hpp; keeping it out of widely included headers means a change to the program
// format rebuilds only the code that uses programs.

#include <memory>

namespace vecto::core {

struct ShaderProgram;

// Value semantics for resolved materials: two references are equal when their programs
// would render the same, so a recompile with the same words never invalidates a frame.
struct ShaderProgramRef final {
    std::shared_ptr<const ShaderProgram> program;
    [[nodiscard]] explicit operator bool() const noexcept {
        return program != nullptr;
    }
    // Defined in shader_program_ref.cpp (it reads the program).
    friend bool operator==(const ShaderProgramRef& a, const ShaderProgramRef& b) noexcept;
};

}  // namespace vecto::core
