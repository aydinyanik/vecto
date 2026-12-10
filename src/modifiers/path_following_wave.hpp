#pragma once

#include <cstddef>

namespace vecto::core {
struct CanonicalPath;
struct BendIntent;
struct BendEvaluationContext;
// Synchronously borrows input/context; a false result leaves partial output for
// the caller to discard in favour of its existing input-passthrough path.
[[nodiscard]] bool evaluate_path_following_wave(const CanonicalPath&, const BendIntent&,
    double tolerance, CanonicalPath& output, std::size_t& segment_count, const BendEvaluationContext&);
}
