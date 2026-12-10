#pragma once
namespace vecto::core {
class Document;
struct ImageIntent;
// Inputs: original document for speed keys, already sampled image settings, and
// artboard timeline seconds. Returns absolute glTF source seconds. Inclusive
// hold endpoints; loop wraps [start,end), and a zero span holds start.
[[nodiscard]] double gltf_source_time(const Document&,const ImageIntent&,double timeline_seconds);
}
