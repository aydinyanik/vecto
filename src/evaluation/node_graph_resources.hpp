#pragma once
#include "vecto/core/graph_field.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/graph_geometry.hpp"

namespace vecto::core {
struct EvalContext;
class GraphResourceContext final {
 public:
  // `outer`, when given, is the evaluation this graph runs in; it outlives the context.
  GraphResourceContext(const Document& document, double frame, GeometryEvaluationContext context,
      ImagePixelResolver images, SoundAudioResolver audio, const EvalContext* outer = nullptr)
      : document_(document), frame_(frame), context_(context), images_(std::move(images)), audio_(std::move(audio)),
        outer_(outer) {}
  GraphFieldPtr field(const Uuid&, std::string& error);
  // `source_look` marks each shape with the object that drew it, so it draws with that object's
  // fills and strokes on the graph owner (Object Properties · Geometry, Source Look).
  GraphGeometryPtr geometry(const Uuid& target, const Uuid& owner, bool source_look, std::string& error);
  // The target branch as world-space draw items with decoded image pixels; null on error.
  const std::vector<DrawItem>* items(const Uuid& target, std::string& error);
 private:
  bool capture(const Uuid& target, std::vector<DrawItem>& items, std::shared_ptr<const EvaluatedPointSource>* points,
      std::string& error);
  const Document& document_;
  double frame_;
  GeometryEvaluationContext context_;
  ImagePixelResolver images_;
  SoundAudioResolver audio_;
  const EvalContext* outer_;
  std::shared_ptr<const Document> snapshot_;
  std::unordered_map<std::string, GraphGeometryPtr> geometry_;
  std::unordered_map<std::string, std::vector<DrawItem>> items_;
};
}
