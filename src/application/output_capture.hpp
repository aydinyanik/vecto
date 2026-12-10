#pragma once
#include "vecto/application/output.hpp"

namespace vecto::application {
// Shared pinned-resource policy for private output captures, after scope preflight.
void pin_output_resources(const core::EditorServices&, OutputSnapshot&);
// Lottie's vector-frame adapter retains the complete artboard simulation closure.
OutputSnapshot capture_replay_output(const core::EditorServices&, core::Uuid, RasterExportPreset);
// Headless export of one saved render setting; simulations replay synchronously.
OutputSnapshot capture_replay_output(const core::EditorServices&, core::Uuid artboard, core::Uuid render_setting,
                                     const core::ArtboardRenderValues&);
// Worker-only: wait for a complete paired simulation publication, or cancel/fail.
// The caller configures and retains the evaluator so sequential samples share replay.
const core::EvaluatedScene& evaluate_complete_output_frame(core::RectangleEvaluator&,
    const OutputSnapshot&, double frame, std::stop_token);
}
