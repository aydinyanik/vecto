#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/graph_texture_source.hpp"
#include "vecto/core/image_intent.hpp"
#include <functional>
#include <optional>
#include <vector>
#include <stop_token>
#include <QtCore/QString>
#include <QtGui/QImage>
class QWidget;
namespace vecto::core {struct EditorServices;}
namespace vecto::ui::windows {
// Uses the same bounded image preparation as Place/Relink; caller commits only after success.
core::ImageIntent prepare_material_texture(const std::string& path,bool embedded,std::stop_token = {});
// A picker of Material graph texture sources (shader-graph.md 5.5, 10.2): `images` lists
// document Images and local files (Image Texture), `canvas` artboards, groups and 2D Material
// object channels (Canvas Texture). `apply` receives the chosen source (kind none for None)
// and, for a local file, the prepared image to embed or link.
struct GraphTexturePickerOptions final {
  bool images{true}, canvas{true};
  std::optional<core::GraphTextureSource> current;
  bool mixed{};
  QString help, label, tooltip, none_tooltip;
  std::function<void(core::GraphTextureSource, const core::ImageIntent*)> apply;
  std::function<void(QString)> failed;
};
QWidget* graph_texture_source_picker(core::EditorServices&,GraphTexturePickerOptions,QWidget* parent);
// Every node in `nodes` reads `source` (a prepared file becomes one hidden Image first), in
// one undo step.
core::ActionResult set_graph_texture_source(core::EditorServices&,const core::Uuid& material,
    const std::vector<core::Uuid>& nodes,core::GraphTextureSource source,const core::ImageIntent* prepared);
// Browse / a typed path on Image Texture nodes: the file at `path` replaces the image the nodes
// read, embedded or linked as the current one is. One undo step.
core::ActionResult replace_graph_texture_file(core::EditorServices&,const core::Uuid& material,
    const std::vector<core::Uuid>& nodes,const std::string& path);
// Reload on Image Texture nodes: each distinct image file the nodes read is read from disk
// again (an embedded image from the file it came from), and cached frames of its numbered
// series are dropped so they are read again too. One undo step; unchanged files change nothing.
core::ActionResult reload_graph_textures(core::EditorServices&,const core::Uuid& material,
    const std::vector<core::Uuid>& nodes);
// The picture an Image Texture node's card shows: the file it plays at document `frame` of a
// timeline at `fps` (texture_sequence.hpp), at most 296 pixels on its long edge, decoded once
// per file content; null without an image.
QImage graph_texture_thumbnail(const core::Document&,const core::PropertyGraphNode&,double frame,double fps);
// The image file an Image Texture node reads, as UTF-8 text; empty without one.
std::string graph_texture_path(const core::Document&,const core::PropertyGraphNode&);
// The Source row of Material graph texture nodes (shader-graph.md 5.5): Images for an Image
// Texture (`image_node`), artboards, groups and 2D Material object channels for a Canvas
// Texture. Every node in `nodes` takes the chosen source in one undo step.
QWidget* material_graph_texture_picker(core::EditorServices&,const core::Uuid& material,
    const std::vector<core::Uuid>& nodes,bool image_node,QWidget* parent,std::function<void()> changed,
    std::function<void(QString)> failed);
}
