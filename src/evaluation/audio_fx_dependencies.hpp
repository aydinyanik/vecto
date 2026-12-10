#pragma once
#include "vecto/core/document_primitives.hpp"
namespace vecto::core {
class Document;
// Only the clip's probe/chain controls and their evaluated spatial inputs.
bool audio_fx_inputs_match(const Document&, const Document&, const Uuid& clip);
}
