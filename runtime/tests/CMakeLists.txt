# Runtime tests: plain executables, no framework. Each returns nonzero on a failed check.

set(VECTO_RUNTIME_SAMPLES "${CMAKE_CURRENT_SOURCE_DIR}/../samples")

foreach(suite format sampling allocation)
  add_executable(vecto_runtime_${suite}_tests ${suite}_tests.cpp check.hpp)
  target_link_libraries(vecto_runtime_${suite}_tests PRIVATE vecto_runtime_tools)
  vecto_runtime_compile_options(vecto_runtime_${suite}_tests)
  add_test(NAME vecto_runtime.${suite} COMMAND vecto_runtime_${suite}_tests "${VECTO_RUNTIME_SAMPLES}")
endforeach()

# GAME-020: the constraint program (round trips, validation, interpreter, targets).
add_executable(vecto_runtime_constraint_tests constraint_tests.cpp check.hpp)
target_link_libraries(vecto_runtime_constraint_tests PRIVATE vecto_runtime_tools)
vecto_runtime_compile_options(vecto_runtime_constraint_tests)
add_test(NAME vecto_runtime.constraints COMMAND vecto_runtime_constraint_tests)

# GAME-021: stateful constraints (rules, frame rates, no allocation per pose) and the vchar
# round trip of the spring_hair sample (its conformance runs with the other samples).
add_executable(vecto_runtime_secondary_motion_tests secondary_motion_tests.cpp check.hpp)
target_link_libraries(vecto_runtime_secondary_motion_tests PRIVATE vecto_runtime_tools)
vecto_runtime_compile_options(vecto_runtime_secondary_motion_tests)
add_test(NAME vecto_runtime.secondary_motion COMMAND vecto_runtime_secondary_motion_tests)

# GAME-052: game code's bone overrides, skinning-only mode and the deformation in effect.
add_executable(vecto_runtime_bone_override_tests bone_override_tests.cpp check.hpp)
target_link_libraries(vecto_runtime_bone_override_tests PRIVATE vecto_runtime_tools)
vecto_runtime_compile_options(vecto_runtime_bone_override_tests)
add_test(NAME vecto_runtime.bone_override COMMAND vecto_runtime_bone_override_tests "${VECTO_RUNTIME_SAMPLES}")
# GAME-044: atlas Sizes (feature bit 19) and straight alpha.
add_executable(vecto_runtime_atlas_variants_tests atlas_variants_tests.cpp check.hpp)
target_link_libraries(vecto_runtime_atlas_variants_tests PRIVATE vecto_runtime_tools)
vecto_runtime_compile_options(vecto_runtime_atlas_variants_tests)
add_test(NAME vecto_runtime.atlas_variants COMMAND vecto_runtime_atlas_variants_tests "${VECTO_RUNTIME_SAMPLES}")
set(_hair_sample "${VECTO_RUNTIME_SAMPLES}/spring_hair.vchar.json")
set(_hair_binary "${CMAKE_CURRENT_BINARY_DIR}/spring_hair.vchar")
set(_hair_json "${CMAKE_CURRENT_BINARY_DIR}/spring_hair.roundtrip.vchar.json")
add_test(NAME vecto_runtime.vchar.secondary.validate COMMAND vchar validate "${_hair_sample}")
add_test(NAME vecto_runtime.vchar.secondary.to_binary COMMAND vchar convert "${_hair_sample}" "${_hair_binary}")
add_test(NAME vecto_runtime.vchar.secondary.to_json COMMAND vchar convert "${_hair_binary}" "${_hair_json}")
add_test(NAME vecto_runtime.vchar.secondary.identical
         COMMAND "${CMAKE_COMMAND}" -E compare_files "${_hair_sample}" "${_hair_json}")
set_tests_properties(vecto_runtime.vchar.secondary.to_json PROPERTIES DEPENDS vecto_runtime.vchar.secondary.to_binary)
set_tests_properties(vecto_runtime.vchar.secondary.identical PROPERTIES DEPENDS vecto_runtime.vchar.secondary.to_json)
# GAME-022: controls, pose sets and Path Follow (round trips, validation, blending, mixer,
# allocation).
add_executable(vecto_runtime_control_tests control_tests.cpp check.hpp)
target_link_libraries(vecto_runtime_control_tests PRIVATE vecto_runtime_tools)
vecto_runtime_compile_options(vecto_runtime_control_tests)
add_test(NAME vecto_runtime.controls COMMAND vecto_runtime_control_tests)

# GAME-061: the sleep check (no solve, skinning or output when nothing changed) and posing
# instances of one character from several threads (pose_batch.hpp).
add_executable(vecto_runtime_sleep_tests sleep_tests.cpp check.hpp)
target_link_libraries(vecto_runtime_sleep_tests PRIVATE vecto_runtime_tools)
vecto_runtime_compile_options(vecto_runtime_sleep_tests)
add_test(NAME vecto_runtime.sleep COMMAND vecto_runtime_sleep_tests "${VECTO_RUNTIME_SAMPLES}")
find_package(Threads REQUIRED)
add_executable(vecto_runtime_thread_tests thread_tests.cpp check.hpp)
target_link_libraries(vecto_runtime_thread_tests PRIVATE vecto_runtime_tools Threads::Threads)
vecto_runtime_compile_options(vecto_runtime_thread_tests)
add_test(NAME vecto_runtime.threads COMMAND vecto_runtime_thread_tests "${VECTO_RUNTIME_SAMPLES}")

# The vchar commands named in the GAME-001 outcome.
set(_sample "${VECTO_RUNTIME_SAMPLES}/cutout_minimal.vchar.json")
set(_binary "${CMAKE_CURRENT_BINARY_DIR}/cutout_minimal.vchar")
set(_json "${CMAKE_CURRENT_BINARY_DIR}/cutout_minimal.roundtrip.vchar.json")
add_test(NAME vecto_runtime.vchar.validate COMMAND vchar validate "${_sample}")
add_test(NAME vecto_runtime.vchar.to_binary COMMAND vchar convert "${_sample}" "${_binary}")
add_test(NAME vecto_runtime.vchar.to_json COMMAND vchar convert "${_binary}" "${_json}")
add_test(NAME vecto_runtime.vchar.identical
         COMMAND "${CMAKE_COMMAND}" -E compare_files "${_sample}" "${_json}")
add_test(NAME vecto_runtime.vchar.pose COMMAND vchar pose "${_binary}" walk 12)
set_tests_properties(vecto_runtime.vchar.to_json PROPERTIES DEPENDS vecto_runtime.vchar.to_binary)
set_tests_properties(vecto_runtime.vchar.identical PROPERTIES DEPENDS vecto_runtime.vchar.to_json)
set_tests_properties(vecto_runtime.vchar.pose PROPERTIES DEPENDS vecto_runtime.vchar.to_binary)

# GAME-007: conformance against the shared samples' references, and `vchar conform`
# passing on every sample and failing on a corrupted reference.
set(_conformance_out "${CMAKE_CURRENT_BINARY_DIR}/conformance")
add_executable(vecto_runtime_conformance_tests conformance_tests.cpp check.hpp)
target_link_libraries(vecto_runtime_conformance_tests PRIVATE vecto_runtime_tools)
vecto_runtime_compile_options(vecto_runtime_conformance_tests)
add_test(NAME vecto_runtime.conformance
         COMMAND vecto_runtime_conformance_tests "${VECTO_RUNTIME_SAMPLES}" "${_conformance_out}")
file(GLOB _references CONFIGURE_DEPENDS "${VECTO_RUNTIME_SAMPLES}/*.reference.json")
foreach(_reference IN LISTS _references)
  get_filename_component(_name "${_reference}" NAME)
  string(REPLACE ".reference.json" "" _stem "${_name}")
  add_test(NAME vecto_runtime.vchar.conform.${_stem}
           COMMAND vchar conform "${_reference}" "${VECTO_RUNTIME_SAMPLES}/${_stem}.vchar.json")
endforeach()
add_test(NAME vecto_runtime.vchar.conform_corrupted
         COMMAND vchar conform "${_conformance_out}/corrupted.reference.json"
                 "${_conformance_out}/corrupted.vchar.json")
set_tests_properties(vecto_runtime.vchar.conform_corrupted PROPERTIES
                     PASS_REGULAR_EXPRESSION "values differ beyond tolerance" DEPENDS vecto_runtime.conformance)
# GAME-030: the mixer's rules.
add_executable(vecto_runtime_mixer_tests mixer_tests.cpp check.hpp)
target_link_libraries(vecto_runtime_mixer_tests PRIVATE vecto_runtime_tools)
vecto_runtime_compile_options(vecto_runtime_mixer_tests)
add_test(NAME vecto_runtime.mixer COMMAND vecto_runtime_mixer_tests "${VECTO_RUNTIME_SAMPLES}")

# GAME-010: mesh attachments and weights (loading, validation, skinning, no allocation
# after warm-up), and the vchar round trip of a file with MESH and WGHT.
add_executable(vecto_runtime_mesh_tests mesh_tests.cpp check.hpp)
target_link_libraries(vecto_runtime_mesh_tests PRIVATE vecto_runtime_tools)
vecto_runtime_compile_options(vecto_runtime_mesh_tests)
add_test(NAME vecto_runtime.mesh COMMAND vecto_runtime_mesh_tests "${VECTO_RUNTIME_SAMPLES}")
set(_mesh_sample "${VECTO_RUNTIME_SAMPLES}/mesh_minimal.vchar.json")
set(_mesh_binary "${CMAKE_CURRENT_BINARY_DIR}/mesh_minimal.vchar")
set(_mesh_json "${CMAKE_CURRENT_BINARY_DIR}/mesh_minimal.roundtrip.vchar.json")
add_test(NAME vecto_runtime.vchar.mesh.validate COMMAND vchar validate "${_mesh_sample}")
add_test(NAME vecto_runtime.vchar.mesh.to_binary COMMAND vchar convert "${_mesh_sample}" "${_mesh_binary}")
add_test(NAME vecto_runtime.vchar.mesh.to_json COMMAND vchar convert "${_mesh_binary}" "${_mesh_json}")
add_test(NAME vecto_runtime.vchar.mesh.identical
         COMMAND "${CMAKE_COMMAND}" -E compare_files "${_mesh_sample}" "${_mesh_json}")
add_test(NAME vecto_runtime.vchar.mesh.pose COMMAND vchar pose "${_mesh_binary}" bend 10 --vertices)
set_tests_properties(vecto_runtime.vchar.mesh.to_json PROPERTIES DEPENDS vecto_runtime.vchar.mesh.to_binary)
set_tests_properties(vecto_runtime.vchar.mesh.identical PROPERTIES DEPENDS vecto_runtime.vchar.mesh.to_json)
set_tests_properties(vecto_runtime.vchar.mesh.pose PROPERTIES DEPENDS vecto_runtime.vchar.mesh.to_binary)

# GAME-011: Live Mesh (SOLV): validation, shared factors, no allocation after warm-up, the
# factor and per-frame times; the vchar round trip of the Vecto-exported live_arm sample.
# (`vchar conform` on its reference, with the bitwise solve-mesh check, runs above.)
add_executable(vecto_runtime_live_mesh_tests live_mesh_tests.cpp check.hpp)
target_link_libraries(vecto_runtime_live_mesh_tests PRIVATE vecto_runtime_tools)
vecto_runtime_compile_options(vecto_runtime_live_mesh_tests)
add_test(NAME vecto_runtime.live_mesh COMMAND vecto_runtime_live_mesh_tests "${VECTO_RUNTIME_SAMPLES}")
set(_solve_sample "${VECTO_RUNTIME_SAMPLES}/live_arm.vchar.json")
set(_solve_binary "${CMAKE_CURRENT_BINARY_DIR}/live_arm.vchar")
set(_solve_json "${CMAKE_CURRENT_BINARY_DIR}/live_arm.roundtrip.vchar.json")
add_test(NAME vecto_runtime.vchar.solve.validate COMMAND vchar validate "${_solve_sample}")
add_test(NAME vecto_runtime.vchar.solve.to_binary COMMAND vchar convert "${_solve_sample}" "${_solve_binary}")
add_test(NAME vecto_runtime.vchar.solve.to_json COMMAND vchar convert "${_solve_binary}" "${_solve_json}")
add_test(NAME vecto_runtime.vchar.solve.identical
         COMMAND "${CMAKE_COMMAND}" -E compare_files "${_solve_sample}" "${_solve_json}")
add_test(NAME vecto_runtime.vchar.solve.pose COMMAND vchar pose "${_solve_binary}" poses 6 --vertices)
set_tests_properties(vecto_runtime.vchar.solve.to_json PROPERTIES DEPENDS vecto_runtime.vchar.solve.to_binary)
set_tests_properties(vecto_runtime.vchar.solve.identical PROPERTIES DEPENDS vecto_runtime.vchar.solve.to_json)
set_tests_properties(vecto_runtime.vchar.solve.pose PROPERTIES DEPENDS vecto_runtime.vchar.solve.to_binary)

# GAME-031: firing events across loops, seeks, crossfades and queues.
add_executable(vecto_runtime_events_tests events_tests.cpp check.hpp)
target_link_libraries(vecto_runtime_events_tests PRIVATE vecto_runtime_tools)
vecto_runtime_compile_options(vecto_runtime_events_tests)
add_test(NAME vecto_runtime.events COMMAND vecto_runtime_events_tests "${VECTO_RUNTIME_SAMPLES}")

# GAME-012: In Front order: the re-stacking rule and no allocation after warm-up on the
# Vecto-exported fold_arm sample; its vchar round trip and triangle order output.
# (`vchar conform` on its reference, with the exact order comparison, runs above.)
add_executable(vecto_runtime_mesh_order_tests mesh_order_tests.cpp check.hpp)
target_link_libraries(vecto_runtime_mesh_order_tests PRIVATE vecto_runtime_tools)
vecto_runtime_compile_options(vecto_runtime_mesh_order_tests)
add_test(NAME vecto_runtime.mesh_order COMMAND vecto_runtime_mesh_order_tests "${VECTO_RUNTIME_SAMPLES}")
set(_order_sample "${VECTO_RUNTIME_SAMPLES}/fold_arm.vchar.json")
set(_order_binary "${CMAKE_CURRENT_BINARY_DIR}/fold_arm.vchar")
set(_order_json "${CMAKE_CURRENT_BINARY_DIR}/fold_arm.roundtrip.vchar.json")
add_test(NAME vecto_runtime.vchar.order.to_binary COMMAND vchar convert "${_order_sample}" "${_order_binary}")
add_test(NAME vecto_runtime.vchar.order.to_json COMMAND vchar convert "${_order_binary}" "${_order_json}")
add_test(NAME vecto_runtime.vchar.order.identical
         COMMAND "${CMAKE_COMMAND}" -E compare_files "${_order_sample}" "${_order_json}")
add_test(NAME vecto_runtime.vchar.order.indices COMMAND vchar pose "${_order_binary}" fold 3 --indices)
set_tests_properties(vecto_runtime.vchar.order.to_json PROPERTIES DEPENDS vecto_runtime.vchar.order.to_binary)
set_tests_properties(vecto_runtime.vchar.order.identical PROPERTIES DEPENDS vecto_runtime.vchar.order.to_json)
set_tests_properties(vecto_runtime.vchar.order.indices PROPERTIES DEPENDS vecto_runtime.vchar.order.to_binary)

# GAME-033: sequence attachments (loading, validation, shown frames, crossfade, no
# allocation after warm-up), and the vchar round trip of a file with SEQN.
add_executable(vecto_runtime_sequence_tests sequence_tests.cpp check.hpp)
target_link_libraries(vecto_runtime_sequence_tests PRIVATE vecto_runtime_tools)
vecto_runtime_compile_options(vecto_runtime_sequence_tests)
add_test(NAME vecto_runtime.sequence COMMAND vecto_runtime_sequence_tests "${VECTO_RUNTIME_SAMPLES}")
set(_sequence_sample "${VECTO_RUNTIME_SAMPLES}/sequence_minimal.vchar.json")
set(_sequence_binary "${CMAKE_CURRENT_BINARY_DIR}/sequence_minimal.vchar")
set(_sequence_json "${CMAKE_CURRENT_BINARY_DIR}/sequence_minimal.roundtrip.vchar.json")
add_test(NAME vecto_runtime.vchar.sequence.validate COMMAND vchar validate "${_sequence_sample}")
add_test(NAME vecto_runtime.vchar.sequence.to_binary COMMAND vchar convert "${_sequence_sample}" "${_sequence_binary}")
add_test(NAME vecto_runtime.vchar.sequence.to_json COMMAND vchar convert "${_sequence_binary}" "${_sequence_json}")
add_test(NAME vecto_runtime.vchar.sequence.identical
         COMMAND "${CMAKE_COMMAND}" -E compare_files "${_sequence_sample}" "${_sequence_json}")
add_test(NAME vecto_runtime.vchar.sequence.pose COMMAND vchar pose "${_sequence_binary}" talk 3 --vertices)
set_tests_properties(vecto_runtime.vchar.sequence.to_json PROPERTIES DEPENDS vecto_runtime.vchar.sequence.to_binary)
set_tests_properties(vecto_runtime.vchar.sequence.identical PROPERTIES DEPENDS vecto_runtime.vchar.sequence.to_json)
set_tests_properties(vecto_runtime.vchar.sequence.pose PROPERTIES DEPENDS vecto_runtime.vchar.sequence.to_binary)

# GAME-013: pose-driven corrections (CORR): validation, Both's two data sets, no allocation
# after warm-up, per-frame times of corrections and Live Mesh on the same arm; the vchar round
# trip of the Vecto-exported corrected_arm sample and a Both pose with corrections. (`vchar
# conform` on both samples' references, against the drift they state, runs above.)
add_executable(vecto_runtime_corrections_tests corrections_tests.cpp check.hpp)
target_link_libraries(vecto_runtime_corrections_tests PRIVATE vecto_runtime_tools)
vecto_runtime_compile_options(vecto_runtime_corrections_tests)
add_test(NAME vecto_runtime.corrections COMMAND vecto_runtime_corrections_tests "${VECTO_RUNTIME_SAMPLES}")
set(_corr_sample "${VECTO_RUNTIME_SAMPLES}/corrected_arm.vchar.json")
set(_corr_binary "${CMAKE_CURRENT_BINARY_DIR}/corrected_arm.vchar")
set(_corr_json "${CMAKE_CURRENT_BINARY_DIR}/corrected_arm.roundtrip.vchar.json")
add_test(NAME vecto_runtime.vchar.corrections.validate COMMAND vchar validate "${_corr_sample}")
add_test(NAME vecto_runtime.vchar.corrections.to_binary COMMAND vchar convert "${_corr_sample}" "${_corr_binary}")
add_test(NAME vecto_runtime.vchar.corrections.to_json COMMAND vchar convert "${_corr_binary}" "${_corr_json}")
add_test(NAME vecto_runtime.vchar.corrections.identical
         COMMAND "${CMAKE_COMMAND}" -E compare_files "${_corr_sample}" "${_corr_json}")
add_test(NAME vecto_runtime.vchar.corrections.pose COMMAND vchar pose "${_corr_binary}" sweep 6 --vertices)
add_test(NAME vecto_runtime.vchar.corrections.both_pose
         COMMAND vchar pose "${VECTO_RUNTIME_SAMPLES}/both_arm.vchar.json" sweep 6 --vertices --deformation corrections)
set_tests_properties(vecto_runtime.vchar.corrections.to_json PROPERTIES DEPENDS vecto_runtime.vchar.corrections.to_binary)
set_tests_properties(vecto_runtime.vchar.corrections.identical PROPERTIES DEPENDS vecto_runtime.vchar.corrections.to_json)
set_tests_properties(vecto_runtime.vchar.corrections.pose PROPERTIES DEPENDS vecto_runtime.vchar.corrections.to_binary)

# GAME-014: Curve Follow (CFOL): loading, a followed mesh moving with its route, validation, no
# allocation after warm-up; the vchar round trip of the Vecto-exported tail_follow sample.
# (`vchar conform` on its reference runs above with the other samples.)
add_executable(vecto_runtime_curve_follow_tests curve_follow_tests.cpp check.hpp)
target_link_libraries(vecto_runtime_curve_follow_tests PRIVATE vecto_runtime_tools)
vecto_runtime_compile_options(vecto_runtime_curve_follow_tests)
add_test(NAME vecto_runtime.curve_follow COMMAND vecto_runtime_curve_follow_tests "${VECTO_RUNTIME_SAMPLES}")
set(_follow_sample "${VECTO_RUNTIME_SAMPLES}/tail_follow.vchar.json")
set(_follow_binary "${CMAKE_CURRENT_BINARY_DIR}/tail_follow.vchar")
set(_follow_json "${CMAKE_CURRENT_BINARY_DIR}/tail_follow.roundtrip.vchar.json")
add_test(NAME vecto_runtime.vchar.follow.validate COMMAND vchar validate "${_follow_sample}")
add_test(NAME vecto_runtime.vchar.follow.to_binary COMMAND vchar convert "${_follow_sample}" "${_follow_binary}")
add_test(NAME vecto_runtime.vchar.follow.to_json COMMAND vchar convert "${_follow_binary}" "${_follow_json}")
add_test(NAME vecto_runtime.vchar.follow.identical
         COMMAND "${CMAKE_COMMAND}" -E compare_files "${_follow_sample}" "${_follow_json}")
add_test(NAME vecto_runtime.vchar.follow.pose COMMAND vchar pose "${_follow_binary}" wave 8 --vertices)
set_tests_properties(vecto_runtime.vchar.follow.to_json PROPERTIES DEPENDS vecto_runtime.vchar.follow.to_binary)
set_tests_properties(vecto_runtime.vchar.follow.identical PROPERTIES DEPENDS vecto_runtime.vchar.follow.to_json)
set_tests_properties(vecto_runtime.vchar.follow.pose PROPERTIES DEPENDS vecto_runtime.vchar.follow.to_binary)

# GAME-032: skins (loading, validation, setup/chosen/combined skins, set_attachment, slot tints,
# the Active Skin track and its step rule in a crossfade, no allocation after warm-up), and the
# vchar round trip of a file with SKNS.
add_executable(vecto_runtime_skins_tests skins_tests.cpp check.hpp)
target_link_libraries(vecto_runtime_skins_tests PRIVATE vecto_runtime_tools)
vecto_runtime_compile_options(vecto_runtime_skins_tests)
add_test(NAME vecto_runtime.skins COMMAND vecto_runtime_skins_tests "${VECTO_RUNTIME_SAMPLES}")
set(_skins_sample "${VECTO_RUNTIME_SAMPLES}/skins_minimal.vchar.json")
set(_skins_binary "${CMAKE_CURRENT_BINARY_DIR}/skins_minimal.vchar")
set(_skins_json "${CMAKE_CURRENT_BINARY_DIR}/skins_minimal.roundtrip.vchar.json")
add_test(NAME vecto_runtime.vchar.skins.validate COMMAND vchar validate "${_skins_sample}")
add_test(NAME vecto_runtime.vchar.skins.to_binary COMMAND vchar convert "${_skins_sample}" "${_skins_binary}")
add_test(NAME vecto_runtime.vchar.skins.to_json COMMAND vchar convert "${_skins_binary}" "${_skins_json}")
add_test(NAME vecto_runtime.vchar.skins.identical
         COMMAND "${CMAKE_COMMAND}" -E compare_files "${_skins_sample}" "${_skins_json}")
set_tests_properties(vecto_runtime.vchar.skins.to_json PROPERTIES DEPENDS vecto_runtime.vchar.skins.to_binary)
set_tests_properties(vecto_runtime.vchar.skins.identical PROPERTIES DEPENDS vecto_runtime.vchar.skins.to_json)

# GAME-034: clips, bounds and attach points (CLIP, PNTS): validation, feature bits, hit tests and
# attach-point transforms after posing, no allocation in the queries; the vchar round trip of the
# clip_points sample and `vchar shapes` with a hit test.
add_executable(vecto_runtime_clip_tests clip_tests.cpp check.hpp)
target_link_libraries(vecto_runtime_clip_tests PRIVATE vecto_runtime_tools)
vecto_runtime_compile_options(vecto_runtime_clip_tests)
add_test(NAME vecto_runtime.clip COMMAND vecto_runtime_clip_tests "${VECTO_RUNTIME_SAMPLES}")
set(_clip_sample "${VECTO_RUNTIME_SAMPLES}/clip_points.vchar.json")
set(_clip_binary "${CMAKE_CURRENT_BINARY_DIR}/clip_points.vchar")
set(_clip_json "${CMAKE_CURRENT_BINARY_DIR}/clip_points.roundtrip.vchar.json")
add_test(NAME vecto_runtime.vchar.clip.validate COMMAND vchar validate "${_clip_sample}")
add_test(NAME vecto_runtime.vchar.clip.to_binary COMMAND vchar convert "${_clip_sample}" "${_clip_binary}")
add_test(NAME vecto_runtime.vchar.clip.to_json COMMAND vchar convert "${_clip_binary}" "${_clip_json}")
add_test(NAME vecto_runtime.vchar.clip.identical
         COMMAND "${CMAKE_COMMAND}" -E compare_files "${_clip_sample}" "${_clip_json}")
add_test(NAME vecto_runtime.vchar.clip.shapes COMMAND vchar shapes "${_clip_binary}" swing 10 0 70)
set_tests_properties(vecto_runtime.vchar.clip.shapes PROPERTIES PASS_REGULAR_EXPRESSION "hit Hand Box")
set_tests_properties(vecto_runtime.vchar.clip.to_json PROPERTIES DEPENDS vecto_runtime.vchar.clip.to_binary)
set_tests_properties(vecto_runtime.vchar.clip.identical PROPERTIES DEPENDS vecto_runtime.vchar.clip.to_json)
set_tests_properties(vecto_runtime.vchar.clip.shapes PROPERTIES DEPENDS vecto_runtime.vchar.clip.to_binary)

# GAME-035: Draw Order (the shared rule, DORD validation, slot order per frame, mixer step rule,
# sleep key, no allocation after warm-up) and the vchar round trip of a file with DORD.
add_executable(vecto_runtime_draw_order_tests draw_order_tests.cpp check.hpp)
target_link_libraries(vecto_runtime_draw_order_tests PRIVATE vecto_runtime_tools)
vecto_runtime_compile_options(vecto_runtime_draw_order_tests)
add_test(NAME vecto_runtime.draw_order COMMAND vecto_runtime_draw_order_tests "${VECTO_RUNTIME_SAMPLES}")
set(_dord_sample "${VECTO_RUNTIME_SAMPLES}/draw_order_minimal.vchar.json")
set(_dord_binary "${CMAKE_CURRENT_BINARY_DIR}/draw_order_minimal.vchar")
set(_dord_json "${CMAKE_CURRENT_BINARY_DIR}/draw_order_minimal.roundtrip.vchar.json")
add_test(NAME vecto_runtime.vchar.draw_order.validate COMMAND vchar validate "${_dord_sample}")
add_test(NAME vecto_runtime.vchar.draw_order.to_binary COMMAND vchar convert "${_dord_sample}" "${_dord_binary}")
add_test(NAME vecto_runtime.vchar.draw_order.to_json COMMAND vchar convert "${_dord_binary}" "${_dord_json}")
add_test(NAME vecto_runtime.vchar.draw_order.identical
         COMMAND "${CMAKE_COMMAND}" -E compare_files "${_dord_sample}" "${_dord_json}")
add_test(NAME vecto_runtime.vchar.draw_order.pose COMMAND vchar pose "${_dord_binary}" swing 12)
set_tests_properties(vecto_runtime.vchar.draw_order.to_json PROPERTIES DEPENDS vecto_runtime.vchar.draw_order.to_binary)
set_tests_properties(vecto_runtime.vchar.draw_order.identical PROPERTIES DEPENDS vecto_runtime.vchar.draw_order.to_json)
set_tests_properties(vecto_runtime.vchar.draw_order.pose PROPERTIES DEPENDS vecto_runtime.vchar.draw_order.to_binary)
