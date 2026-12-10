# Warning and floating-point rules for the extension's own sources (plan section 5):
# the same warning set as vecto_model, warnings as errors, no fast-math and no
# floating-point contraction on every platform. godot-cpp's headers are SYSTEM headers,
# so these flags judge only this project's code.
function(vecto_godot_strict_flags target)
    if(MSVC)
        # MSVC and clang-cl (MSVC-style driver).
        target_compile_options(${target} PRIVATE /W4 /permissive- /WX)
        if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
            # clang-cl: /fp:precise would mean -ffp-model=precise, which allows
            # contraction; state the two rules directly instead.
            target_compile_options(${target} PRIVATE /clang:-ffp-contract=off /clang:-fno-fast-math)
        else()
            # MSVC: /fp:precise does not contract unless /fp:contract is given.
            target_compile_options(${target} PRIVATE /fp:precise)
        endif()
        target_link_options(${target} PRIVATE /WX)
    else()
        # GCC, Clang, AppleClang and Emscripten.
        target_compile_options(
            ${target}
            PRIVATE
                -Wall
                -Wextra
                -Wpedantic
                -Werror
                -ffp-contract=off
                -fno-fast-math
        )
        if(APPLE)
            target_link_options(${target} PRIVATE -Wl,-fatal_warnings)
        elseif(NOT EMSCRIPTEN)
            # --no-undefined turns the shared-library link into a real link check.
            target_link_options(${target} PRIVATE -Wl,--fatal-warnings -Wl,--no-undefined)
        endif()
    endif()
endfunction()
