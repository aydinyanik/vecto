#include "modifier_demo_scene.hpp"
#include "vecto/core/editor.hpp"
#include "vecto/application/lottie_export.hpp"
#include "vecto/application/svg_export.hpp"
#include "vecto/application/svg_import.hpp"
#include <QtCore/QtCore>
#include <algorithm>
#include <iostream>

namespace {
using namespace vecto;
using namespace help_demo;
constexpr double end_frame = 90;
void require(bool value, const std::string& message) { if (!value) throw std::runtime_error(message); }
void write(const QString& filename, const QByteArray& bytes) {
  QFile file(filename);
  require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(), "Cannot write " + filename.toStdString());
}
QJsonValue json(const core::AnimationValue& value) {
  return std::visit([](const auto& v) -> QJsonValue {
    using T = std::decay_t<decltype(v)>;
    if constexpr (std::is_same_v<T, std::string>) return QString::fromStdString(v);
    else if constexpr (std::is_same_v<T, core::Color>) throw std::runtime_error("Unexpected demo color parameter");
    else if constexpr (std::is_same_v<T, std::int64_t>) return QJsonValue(qint64(v));
    else return QJsonValue(v);
  }, value);
}
void key(core::Document& d, core::Uuid owner, const std::string& property, double frame,
         const core::AnimationValue& value, bool discrete = false) {
  require(d.upsert_animation_key(owner, demo_property(d,owner,property), frame, value, discrete ? core::AnimationInterpolation::step :
      core::AnimationInterpolation::linear).has_value(), "Cannot key demo property " + property);
}
void artwork(core::Document& d, core::Uuid board, core::Uuid parent,
             const application::SvgImportNode& node, bool stroke, bool open,
             std::vector<core::Uuid>& paths, std::size_t index = 0) {
  if (node.kind == application::SvgImportNode::Kind::path) {
    auto contours = node.contours;
    if (open) for (auto& contour : contours) if (contour.closed) {
      contour.closed = false; contour.segments.pop_back();
    }
    const auto id = d.create_path({board, parent, index}, node.transform, contours);
    require(d.find_path(id), "Cannot create wordmark path " + node.name + " (" + std::to_string(node.contours.size()) + " contours)");
    auto path = *d.find_path(id);
    if (!node.name.empty()) path.name = node.name;
    path.even_odd = node.even_odd;
    require(d.replace_path(id, path), "Preserve wordmark contour winding");
    style(d,id,stroke,{255,174,115,255});
    paths.push_back(id);
    return;
  }
  require(node.kind == application::SvgImportNode::Kind::group, "Wordmark must contain vector paths only");
  const auto group = d.create_group({board, parent, index}, node.transform, node.name.empty() ? "SVG group" : node.name);
  require(!group.text().empty(), "Cannot create wordmark group " + node.name);
  std::size_t child_index = 0;
  for (const auto& child : node.children) artwork(d, board, group, child, stroke, open, paths, child_index++);
}
void branch(core::Document& d, core::Uuid board, core::Uuid parent) {
  // Three open contours share a genuine junction; disconnected letter outlines cannot demonstrate this setting.
  std::vector<core::PathContourIntent> contours;
  for (const auto end : {core::Point{65,130}, core::Point{345,100}, core::Point{345,160}}) {
    core::PathContourIntent contour; contour.id = core::make_uuid_v7();
    contour.anchors = {{core::make_uuid_v7(), {215,130}, {}, {}}, {core::make_uuid_v7(), end, {}, {}}};
    contour.segments = {core::make_uuid_v7()}; contours.push_back(std::move(contour));
  }
  const auto id = d.create_path({board,parent,1}, {}, contours);
  require(d.find_path(id), "Create connected junction helper");
  style(d,id,true,{123,206,210,255},3);
}
QByteArray svg(application::OutputSnapshot snapshot, int frame) {
  snapshot.frame = frame;
  auto encoded = application::encode_svg(application::evaluate_output(snapshot), {}, {}, {});
  require(!encoded.bytes.empty() && !encoded.embedded_images && !encoded.rasterized_scopes && !encoded.rasterized_fills,
          "Help example must remain vector-only");
  return QByteArray(reinterpret_cast<const char*>(encoded.bytes.data()), qsizetype(encoded.bytes.size()));
}
QJsonObject fit_viewport(core::Document& document, core::Document& original,
                        core::Uuid viewport, const Recipe& recipe, bool deformer) {
  // Frame the whole evaluated sweep, not just its poster. A fixed viewport keeps
  // the comparison steady while avoiding artboard clipping of bent letters.
  double left = 105, top = 140, right = 535, bottom = 220;
  const auto include = [&](core::Rect bounds) {
    left = std::min(left,bounds.x); top = std::min(top,bounds.y);
    right = std::max(right,bounds.x+bounds.width); bottom = std::max(bottom,bounds.y+bounds.height);
  };
  if (deformer) {
    double width = 430, height = 120;
    for (const auto& [property,value] : recipe.settings) {
      if (property == "bend.width") width = std::get<double>(value);
      if (property == "bend.height") height = std::get<double>(value);
    }
    for (const auto& value : recipe.values) {
      if (recipe.property == "bend.width") width = std::max(width,std::get<double>(value));
      if (recipe.property == "bend.height") height = std::max(height,std::get<double>(value));
    }
    include({105,120,width,height});
  }
  core::Editor editor(document);
  auto snapshot = application::capture_output(editor,{});
  for (int frame = 0; frame <= int(end_frame); ++frame) {
    snapshot.frame = frame;
    const auto scene = application::evaluate_output(snapshot);
    for (const auto& item : scene.items)
      if (item.paint_visible && item.path && !item.path->elements.empty()) include(item.visual_bounds);
  }
  const auto scale = std::min({1.,592./(right-left),312./(bottom-top)});
  const auto x = 320.-(left+right)*.5*scale, y = 180.-(top+bottom)*.5*scale;
  for (auto* d : {&document,&original}) {
    auto group = *d->find_group(viewport);
    group.transform = {{x,y},0,{scale,scale}};
    require(d->replace_group(viewport,group),"Frame evaluated help artwork");
  }
  return {{"x",x},{"y",y},{"scale",scale}};
}
struct Scene {
  core::Document document, original;
  core::Uuid viewport;
  QJsonArray keys;
};
Scene scene(const Recipe& r, const application::SvgArtwork& source) {
  core::Document d;
  auto board = d.artboard(); board.width = 640; board.height = 360;
  board.name = "VECTO — " + name(r.kind) + " — " + r.label;
  board.transparent_background = true; board.timeline.fps = 30;
  board.timeline.playback_start = 0; board.timeline.playback_end = int(end_frame);
  require(d.replace_artboard(board), "Create help artboard");
  const auto viewport = d.create_group({board.id,{},0},{},"Help viewport");
  require(d.find_group(viewport),"Create help viewport");
  const auto kind = deformer_kind(r.kind);
  const bool deformer = kind.has_value();
  // Deformer cages use a top-left local origin; the source sits inside that cage.
  const auto transform = core::TransformIntent{{105,deformer ? 120. : 140.},0,{1,1}};
  core::Uuid modifier;
  if (deformer) {
    modifier = d.create_deformer(*kind, {board.id,viewport,0}, transform, {430,120});
    require(d.find_bend(modifier),"Create deformer example");
    prepare_deformer(d,board.id,viewport,modifier);
  } else {
    modifier = d.create_generate_modifier(r.kind == Kind::trim ? core::GenerateModifierKind::trim :
        core::GenerateModifierKind::rounding, {board.id,viewport,0}, transform);
  }
  const double scale = 430. / source.width;
  const auto centered = d.create_group({board.id,modifier,0}, {{0,deformer ? 20. : 0.},0,{scale,scale}}, "VECTO wordmark");
  const bool stroke = stroke_only(r.kind);
  std::vector<core::Uuid> paths;
  artwork(d,board.id,centered,source.root,stroke,r.kind == Kind::curl,paths);
  if (r.network) branch(d,board.id,modifier);
  // Capture the unmodified source before authoring the controlled parameter sweep.
  auto original = d;
  for (auto id : paths) {
    style(original,id,true,{156,174,196,255});
  }
  if (deformer) { auto v = *original.find_bend(modifier); v.enabled = false; require(original.replace_bend(modifier,v),"Bypass deformer"); }
  else { auto v = *original.find_generate_modifier(modifier); v.enabled = false;
    require(original.replace_generate_modifier(modifier,v),"Bypass modifier"); }
  for (const auto& [property,value] : r.settings) if (property != r.property) key(d,modifier,property,0,value,true);
  QJsonArray keys;
  for (std::size_t i=0; i<r.values.size(); ++i) {
    const double frame = r.discrete ? end_frame * double(i) / double(r.values.size()) :
        end_frame * double(i) / double(r.values.size()-1);
    key(d,modifier,r.property,frame,r.values[i],r.discrete);
    keys.append(QJsonObject{{"frame",frame},{"value",json(r.values[i])}});
  }
  return {std::move(d),std::move(original),viewport,std::move(keys)};
}
QJsonObject build(const Recipe& r, Scene& prepared, const QDir& directory, int index) {
  auto& d = prepared.document;
  auto& original = prepared.original;
  const auto viewport = prepared.viewport;
  const bool deformer = deformer_kind(r.kind).has_value(), stroke = stroke_only(r.kind);
  const auto view = fit_viewport(d,original,viewport,r,deformer);
  core::Editor editor(d), original_editor(original);
  auto snapshot = application::capture_output(editor,{});
  auto candidate = application::analyze_lottie(snapshot,application::LottieQuality::high);
  const auto stem = QString::fromStdString(name(r.kind)) + '-' + QString::number(index);
  write(directory.filePath(stem + ".report.json"), QByteArray::fromStdString(candidate.report()));
  const bool lottie = candidate.exportable() && candidate.assets.empty();
  QByteArray playback;
  if (lottie) playback = QByteArray::fromStdString(candidate.json);
  else {
    // Preserve exact evaluated states when coherent Lottie conversion is blocked
    // by topology or its bounded probe budget. Never interpolate incompatible paths.
    QJsonArray frames;
    for (int frame=0; frame<=int(end_frame); ++frame) frames.append(QString::fromUtf8(svg(snapshot,frame)));
    playback = QJsonDocument(QJsonObject{{"format","svg-frames"},{"frames",frames}}).toJson(QJsonDocument::Compact);
  }
  write(directory.filePath(stem + ".json"), playback);
  write(directory.filePath(stem + "-original.svg"),svg(application::capture_output(original_editor,{}),0));
  for (const auto frame : {0,45,90}) write(directory.filePath(stem + '-' + QString::number(frame) + ".svg"),svg(snapshot,frame));
  // Script-wrapped data loads lazily under file:// without fetch, XHR, or a local server.
  write(directory.filePath(stem + ".js"), "window.vectoHelpAnimation(" + QJsonDocument(QJsonArray{stem}).toJson(QJsonDocument::Compact).mid(1).chopped(1)
        + "," + playback + ");\n");
  QJsonObject cage;
  if (deformer) {
    cage = {{"x",105},{"y",120},{"width",430},{"height",120},{"axis","horizontal"},{"start",0},{"end",1}};
    for (const auto& [property,value] : r.settings)
      if (property.starts_with("bend.")) cage[QString::fromStdString(property.substr(5))] = json(value);
  }
  return {{"id",stem},{"kind",QString::fromStdString(name(r.kind))},{"property",QString::fromStdString(r.property)},
      {"label",QString::fromStdString(r.label)},{"keys",prepared.keys},{"discrete",r.discrete},{"time",r.time},
      {"displayScale",r.display_scale},{"suffix",QString::fromStdString(r.suffix)},
      {"note",QString::fromStdString(r.note)},{"frames",end_frame},{"fps",30},{"strokeOnly",stroke},{"cage",cage},
      {"playback",lottie ? "lottie" : "svg-frames"},{"viewport",view}};
}
} // namespace
int main(int argc, char** argv) {
  QCoreApplication app(argc,argv);
  try {
    require(argc==3,"Usage: vecto-help-demos <output-directory> <wordmark.svg>");
    QDir directory(QString::fromLocal8Bit(argv[1])); require(directory.mkpath("."),"Create demo directory");
    QFile file(QString::fromLocal8Bit(argv[2])); require(file.open(QIODevice::ReadOnly),"Read VECTO wordmark");
    const auto bytes = file.readAll();
    const auto source = application::decode_svg({reinterpret_cast<const std::uint8_t*>(bytes.data()),std::size_t(bytes.size())});
    require(source.width>0 && source.height>0,"Wordmark dimensions");
    const auto examples = recipes();
    std::vector<Scene> scenes;
    // Validate all authored keys/references before the expensive geometry exports.
    for (const auto& recipe : examples) scenes.push_back(scene(recipe,source));
    QJsonArray demos;
    for (std::size_t index=0; index<examples.size(); ++index)
      demos.append(build(examples[index],scenes[index],directory,int(index)));
    write(directory.filePath("manifest.json"),QJsonDocument(demos).toJson());
    std::cout << "OK: " << demos.size() << " evaluated modifier help examples\n";
    return 0;
  } catch (const std::exception& error) { std::cerr << "ERROR: " << error.what() << '\n'; return 1; }
}
