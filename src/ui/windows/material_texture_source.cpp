#include "material_texture_source.hpp"
#include "image_link_job.hpp"
#include "file_browser_dialog.hpp"
#include "object_reference_picker.hpp"
#include "attribute_help.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/material_commands.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/graph_shader.hpp"
#include "vecto/core/gltf_source.hpp"
#include "vecto/core/texture_sequence.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/image_io/texture_pixels.hpp"
#include <QtCore/QBuffer>
#include <QtCore/QFile>
#include <QtCore/QPointer>
#include <QtGui/QImageReader>
#include <map>
#include <filesystem>
#include "vecto/core/property_graph_node_kind.hpp"
namespace vecto::ui::windows {
core::ImageIntent prepare_material_texture(const std::string& path,bool embedded,std::stop_token stop) {
  if(stop.stop_requested())throw std::runtime_error("Cancelled");
  core::ImageIntent image;image.locator=path;image.relative_path=false;
  image.name=core::reference_utf8_path(std::filesystem::path(std::u8string(path.begin(),path.end())).filename());
  // Validate the supported texture formats and dimensions before full preparation.
  ImageLinkJob::read_source(image,std::filesystem::path(std::u8string(path.begin(),path.end())),true,stop);
  const auto size=image_io::inspect_texture(image.original->bytes,{},stop);
  if(size.width>8192 || size.height>8192)throw std::runtime_error("Material texture exceeds 8192 pixels");
  auto prepared=ImageLinkJob::prepare(std::move(image),false,stop);
  if(!prepared.pixels || (prepared.pixels->half_rgba.empty() && !prepared.pixels->external))throw std::runtime_error(prepared.pixels?prepared.pixels->status:"Image preparation failed");
  prepared.intent.width=size.width;prepared.intent.height=size.height;
  prepared.intent.embedded=embedded;
  return std::move(prepared.intent);
}
namespace {
// Picker values for graph texture sources: an Image id, "artboard:<id>", "group:<id>",
// "channel:<material>:<channel>", "imported:<reference>:<texture>" (a texture embedded in an
// imported glTF file), or the file choices "file_embed" / "file_link".
std::optional<std::string> graph_source_value(const core::GraphTextureSource& source) {
  switch(source.kind) {
    case core::GraphTextureSourceKind::image:return source.target.text();
    case core::GraphTextureSourceKind::artboard:return "artboard:"+source.target.text();
    case core::GraphTextureSourceKind::group:return "group:"+source.target.text();
    case core::GraphTextureSourceKind::material_channel:return "channel:"+source.target.text()+":"+source.channel;
    case core::GraphTextureSourceKind::imported:return "imported:"+source.target.text()+":"+std::to_string(source.texture);
    case core::GraphTextureSourceKind::none:break;
  }
  return std::nullopt;
}
// The name an embedded glTF texture shows: its image's name, else its number in the file.
QString imported_texture_name(const core::Document& document,const core::Uuid& reference,std::size_t texture) {
  const auto* image=document.raster.find_image(reference);
  if(!image || !image->gltf_source || texture>=image->gltf_source->textures.size())
    return QStringLiteral("Missing Imported Texture — Choose Source");
  const auto& source=*image->gltf_source;
  const auto at=source.textures[texture].image;
  const auto name=at<source.images.size() && !source.images[at].name.empty()?QString::fromStdString(source.images[at].name)
                                                                            :QStringLiteral("Texture %1").arg(texture+1);
  return QStringLiteral("Imported — %1 · %2").arg(QString::fromStdString(image->name),name);
}
core::GraphTextureSource graph_source_of(const std::string& value) {
  core::GraphTextureSource source;
  if(value.starts_with("artboard:")) {
    source.kind=core::GraphTextureSourceKind::artboard;source.target=core::Uuid{value.substr(9)};
  } else if(value.starts_with("group:")) {
    source.kind=core::GraphTextureSourceKind::group;source.target=core::Uuid{value.substr(6)};
  } else if(value.starts_with("channel:")) {
    const auto split=value.find(':',8);
    source.kind=core::GraphTextureSourceKind::material_channel;
    source.target=core::Uuid{value.substr(8,split-8)};source.channel=value.substr(split+1);
  } else if(value.starts_with("imported:")) {
    const auto split=value.find(':',9);
    source.kind=core::GraphTextureSourceKind::imported;
    source.target=core::Uuid{value.substr(9,split-9)};
    source.texture=std::uint32_t(std::stoul(value.substr(split+1)));
  } else {
    source.kind=core::GraphTextureSourceKind::image;source.target=core::Uuid{value};
  }
  return source;
}
}  // namespace

QWidget* graph_texture_source_picker(core::EditorServices& editor,GraphTexturePickerOptions options,QWidget* parent) {
  using Picker=TypedReferencePicker<std::string>;
  const auto display=[&editor](const std::string& value) {
    const auto& document=editor.session.document();
    if(value.starts_with("group:")) {
      const auto* group=document.find_group(core::Uuid{value.substr(6)});
      return group?QStringLiteral("Group — ")+QString::fromStdString(group->name):QStringLiteral("Missing Group — Choose Source");
    }
    if(value.starts_with("artboard:")) {
      const auto* board=document.find_artboard(core::Uuid{value.substr(9)});
      return board?QStringLiteral("Artboard — ")+QString::fromStdString(board->name):QStringLiteral("Missing Artboard — Choose Source");
    }
    if(value.starts_with("channel:")) {
      const auto split=value.find(':',8);
      const core::Uuid owner{value.substr(8,split-8)};
      if(!core::is_material(document,owner))return QStringLiteral("Missing Material — Choose Source");
      return QStringLiteral("Material — %1 · %2").arg(QString::fromUtf8(document.name_of(owner).data()),
          QString::fromStdString(value.substr(split+1)));
    }
    if(value.starts_with("imported:")) {
      const auto split=value.find(':',9);
      return imported_texture_name(document,core::Uuid{value.substr(9,split-9)},std::stoul(value.substr(split+1)));
    }
    const auto* image=document.raster.find_image(core::Uuid{value});
    if(!image || !image->original)return QStringLiteral("Missing Image — Relink");
    return QString::fromStdString(image->name);
  };
  const bool images=options.images,canvas=options.canvas;
  auto* picker=new Picker({[&editor,apply=options.apply,parent=QPointer<QWidget>(parent),failed=options.failed](std::optional<std::string> value) {
    try {
      std::optional<core::ImageIntent> prepared;
      core::GraphTextureSource source;
      if(value && (*value=="file_link" || *value=="file_embed")) {
        const auto expected=editor.automation.state();
        const auto path=run_file_browser(parent,{.title="Image Texture",.filters="Images (*.png *.jpg *.jpeg)"});
        if(path.isEmpty())return;
        prepared=prepare_material_texture(path.toStdString(),*value=="file_embed");
        if(editor.automation.state()!=expected)throw std::runtime_error("Document changed while choosing the texture; select it again");
        source.kind=core::GraphTextureSourceKind::image;
      } else if(value) {
        source=graph_source_of(*value);
      }
      apply(source,prepared?&*prepared:nullptr);
    } catch(const std::exception& error) {failed(QString::fromUtf8(error.what()));}
  },display,{},[&editor,images,canvas](const QMimeData* mime)->std::optional<std::string> {
    const auto id=object_reference_from_mime(mime);
    if(!id)return std::nullopt;
    const auto& document=editor.session.document();
    if(images && document.raster.find_image(*id))return id->text();
    if(canvas && document.find_group(*id))return "group:"+id->text();
    if(canvas && document.find_artboard(*id))return "artboard:"+id->text();
    return std::nullopt;
  },{}},parent);
  picker->setObjectName(options.help);
  picker->setLabels(options.label,"None",options.tooltip,options.none_tooltip);
  picker->setChoices([&editor,images,canvas] {
    const auto& document=editor.session.document();
    Picker::Choices choices{{"None",{}}};
    if(images) {
      choices.emplace_back("Local Image — Embed…",std::string("file_embed"));
      choices.emplace_back("Local Image — Link / Relink…",std::string("file_link"));
      for(const auto& image:document.raster.images()) {
        if(!core::material_texture_image_supported(image))continue;
        if(choices.size()>=512)break;
        choices.emplace_back(QString::fromStdString(image.name),image.id.text());
      }
      // Textures embedded in imported glTF files.
      for(const auto& image:document.raster.images()) {
        if(!image.gltf_source)continue;
        for(std::size_t texture=0;texture<image.gltf_source->textures.size() && choices.size()<512;++texture)
          choices.emplace_back(imported_texture_name(document,image.id,texture),
                               "imported:"+image.id.text()+":"+std::to_string(texture));
      }
    }
    if(!canvas)return choices;
    for(const auto& board:document.artboards()) {
      if(choices.size()>=512)break;
      choices.emplace_back(QStringLiteral("Artboard — ")+QString::fromStdString(board.name),"artboard:"+board.id.text());
      // A 2D Material object on the artboard: one choice per channel (its Image Outputs).
      const auto owner=core::artboard_material(document,board.id);
      const auto* graph=owner?core::material_channel_graph(document,*owner):nullptr;
      if(graph)for(const auto& node:graph->nodes) {
        if(node.kind!=core::PropertyGraphNodeKind::fx_output || node.name.empty() || choices.size()>=512)continue;
        choices.emplace_back(QStringLiteral("Material — %1 · %2").arg(QString::fromUtf8(document.name_of(*owner).data()),
            QString::fromStdString(node.name)),"channel:"+owner->text()+":"+node.name);
      }
    }
    for(const auto& group:document.groups()) {
      if(choices.size()>=512)break;
      choices.emplace_back(QStringLiteral("Group — ")+QString::fromStdString(group.name),"group:"+group.id.text());
    }
    return choices;
  });
  picker->setReference(options.current?graph_source_value(*options.current):std::nullopt);
  picker->setMixed(options.mixed);
  picker->setAttributeHelp(options.help);
  return picker;
}

core::ActionResult set_graph_texture_source(core::EditorServices& editor,const core::Uuid& material,
    const std::vector<core::Uuid>& nodes,core::GraphTextureSource source,const core::ImageIntent* prepared) {
  // One undo step: an embedded file becomes one hidden Image, then every node reads it.
  const bool transaction=nodes.size()>1;
  if(transaction)(void)editor.session.begin_transaction("Set Texture Source");
  core::ActionResult result{true,{}};
  for(std::size_t i=0;i<nodes.size() && result.ok;++i) {
    result=editor.materials.set_graph_texture(material,nodes[i],source,prepared);
    if(prepared && result.ok) {
      // Later nodes read the Image the first one created.
      const auto* graph=editor.session.document().surface_materials.graph(material);
      const auto found=std::ranges::find(graph->nodes,nodes[i],&core::PropertyGraphNode::id);
      source=found->texture_source;prepared=nullptr;
    }
  }
  if(transaction) {
    if(result.ok)(void)editor.session.commit_transaction();else (void)editor.session.cancel_transaction();
  }
  return result;
}
core::ActionResult replace_graph_texture_file(core::EditorServices& editor,const core::Uuid& material,
    const std::vector<core::Uuid>& nodes,const std::string& path) {
  // A replacement keeps the current storage: embedded stays embedded, linked stays linked.
  bool embedded=false;
  const auto& document=editor.session.document();
  if(const auto* graph=document.surface_materials.graph(material))
    if(const auto* node=nodes.empty()?nullptr:core::graph_node(*graph,nodes.front()))
      if(node->texture_source.kind==core::GraphTextureSourceKind::image)
        if(const auto* image=document.raster.find_image(node->texture_source.target))embedded=image->embedded;
  core::ImageIntent prepared;
  try {
    prepared=prepare_material_texture(path,embedded);
  } catch(const std::exception& error) {
    return {false,"Cannot read "+path+": "+error.what()};
  }
  core::GraphTextureSource source;
  source.kind=core::GraphTextureSourceKind::image;
  return set_graph_texture_source(editor,material,nodes,std::move(source),&prepared);
}
QWidget* material_graph_texture_picker(core::EditorServices& editor,const core::Uuid& material,
    const std::vector<core::Uuid>& nodes,bool image_node,QWidget* parent,std::function<void()> changed,
    std::function<void(QString)> failed) {
  GraphTexturePickerOptions options;
  options.images=image_node;
  options.canvas=!image_node;
  options.help=image_node?QStringLiteral("shader_graph.image_texture.source"):QStringLiteral("shader_graph.canvas_texture.source");
  options.label=QStringLiteral("Source");
  options.tooltip=QStringLiteral("Choose what this node reads");
  options.none_tooltip=QStringLiteral("Read no source (white)");
  options.failed=failed;
  // The shown value: the first node's source; mixed when the nodes differ.
  if(const auto* graph=editor.session.document().surface_materials.graph(material))
    for(const auto& node:graph->nodes)if(std::ranges::find(nodes,node.id)!=nodes.end()) {
      if(options.current && *options.current!=node.texture_source)options.mixed=true;
      else if(!options.current)options.current=node.texture_source;
    }
  options.apply=[&editor,material,nodes,changed,failed](core::GraphTextureSource source,const core::ImageIntent* prepared) {
    const auto result=set_graph_texture_source(editor,material,nodes,std::move(source),prepared);
    if(!result.ok)failed(QString::fromStdString(result.message));else changed();
  };
  return graph_texture_source_picker(editor,std::move(options),parent);
}
namespace {
// The whole-number timing settings of an Image Texture as stored (wires are not followed).
core::TextureSequenceSettings stored_sequence(const core::PropertyGraphNode& node) {
  const auto whole = [&](std::string_view id, std::int64_t fallback) {
    const auto* value = core::graph_shader_value(node, id);
    const auto* number = value ? std::get_if<std::int64_t>(value) : nullptr;
    return number ? *number : fallback;
  };
  core::TextureSequenceSettings settings;
  const auto* timing = core::graph_shader_value(node, core::kShaderTiming);
  const auto* mode = timing ? std::get_if<std::string>(timing) : nullptr;
  settings.timing = mode && *mode == "time"  ? core::TextureSequenceTiming::time
                  : mode && *mode == "range" ? core::TextureSequenceTiming::range
                                             : core::TextureSequenceTiming::frame;
  settings.range_start = whole(core::kShaderRangeStart, settings.range_start);
  settings.range_end = whole(core::kShaderRangeEnd, settings.range_end);
  settings.loops = whole(core::kShaderLoops, settings.loops);
  settings.frame_start = whole(core::kShaderFrameStart, settings.frame_start);
  settings.frame_end = whole(core::kShaderFrameEnd, settings.frame_end);
  settings.frame_rate = whole(core::kShaderFrameRate, settings.frame_rate);
  settings.start_offset = whole(core::kShaderStartOffset, settings.start_offset);
  return settings;
}

QImage decode_thumbnail(QIODevice& device) {
  QImageReader reader(&device);
  reader.setAutoTransform(true);
  constexpr int edge = 296;
  const auto size = reader.size();
  if (size.isValid() && std::max(size.width(), size.height()) > edge)
    reader.setScaledSize(size.scaled(edge, edge, Qt::KeepAspectRatio));
  auto decoded = reader.read();
  if (!decoded.isNull() && std::max(decoded.width(), decoded.height()) > edge)
    decoded = decoded.scaled(edge, edge, Qt::KeepAspectRatio, Qt::SmoothTransformation);
  return decoded;
}
}  // namespace

QImage graph_texture_thumbnail(const core::Document& document,const core::PropertyGraphNode& node,double frame,double fps) {
  if(node.kind!=core::PropertyGraphNodeKind::shader_image_texture || node.texture_source.kind!=core::GraphTextureSourceKind::image)
    return {};
  const auto* image=document.raster.find_image(node.texture_source.target);
  if(!image || !image->original)return {};
  // The file this frame plays: another file of a numbered series, else the image itself.
  std::shared_ptr<const core::ImageOriginal> original=image->original;
  std::string key=image->digest;
  const auto settings=stored_sequence(node);
  if(settings.frame_start!=settings.frame_end && !image->locator.empty()) {
    const auto file=core::reference_file_path(image->locator);
    const auto text=file.filename().u8string();
    const auto name=core::texture_sequence_name(std::string(text.begin(),text.end()));
    const auto number=core::texture_sequence_number(settings,frame,fps);
    std::string revision;
    if(name && name->number!=number)
      if(auto bytes=core::texture_sequence_frame(file,number,revision)) {
        original=std::move(bytes);
        key=revision;
      }
  }
  // Decoded once per content; a series replaces the oldest pictures as it plays.
  static std::map<std::string,QImage> cache;
  if(const auto found=cache.find(key);found!=cache.end())return found->second;
  QImage decoded;
  if(!original->bytes.empty()) {
    QBuffer buffer;
    buffer.setData(QByteArray::fromRawData(reinterpret_cast<const char*>(original->bytes.data()),qsizetype(original->bytes.size())));
    decoded=decode_thumbnail(buffer);
  } else {
    QFile file(QString::fromStdString(image->locator));
    decoded=decode_thumbnail(file);
  }
  if(cache.size()>=128)cache.clear();
  cache.emplace(key,decoded);
  return decoded;
}
std::string graph_texture_path(const core::Document& document,const core::PropertyGraphNode& node) {
  if(node.kind!=core::PropertyGraphNodeKind::shader_image_texture || node.texture_source.kind!=core::GraphTextureSourceKind::image)
    return {};
  const auto* image=document.raster.find_image(node.texture_source.target);
  return image?image->locator:std::string{};
}
core::ActionResult reload_graph_textures(core::EditorServices& editor,const core::Uuid& material,
    const std::vector<core::Uuid>& nodes) {
  return editor.materials.reload_graph_textures(material,nodes,[](const std::string& path,bool embedded) {
    return prepare_material_texture(path,embedded);
  });
}
}
