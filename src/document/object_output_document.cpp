#include "vecto/core/object_output.hpp"

namespace vecto::core {

bool Document::set_object_output(const Uuid& id, const GeneratedSelectionOutputs& selections,
                                 GeometryOutput geometry) {
  if (!supports_geometry_output(*this, id) || effective_lock(id, LockScope::full_branch) ||
      (geometry != GeometryOutput::curves && geometry != GeometryOutput::points_only)) return false;
  auto* object = mutable_object_of(id);
  if (object->selection_outputs == selections && object->geometry_output == geometry) return true;
  object->selection_outputs = selections;
  object->geometry_output = geometry;
  mark_changed({id}, false);
  return true;
}

}  // namespace vecto::core
