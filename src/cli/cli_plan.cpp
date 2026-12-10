#include "cli_plan.hpp"
#include "../ui/desktop/output_naming.hpp"
#include "vecto/application/output_batch.hpp"
#include "vecto/application/output_channels.hpp"
#include "vecto/core/artboard_render_settings.hpp"
#include <algorithm>
#include <stdexcept>
#include "vecto/application/output_sprite_sheet.hpp"

namespace vecto::cli {
namespace {
std::string available_boards(const core::Document& document) {
  std::string text=" Available artboards:";
  for(const auto& board:document.artboards()) text+="\n  "+board.name+" ["+board.id.text()+"]";
  return text;
}
std::vector<const core::ArtboardIntent*> select_boards(const core::Document& document,const Options& options) {
  std::vector<const core::ArtboardIntent*> selected;
  if(options.batch || options.all_artboards) {
    for(const auto& board:document.artboards())
      if(!options.batch || board.batch_selected) selected.push_back(&board);
    return selected;
  }
  if(options.artboards.empty()) {
    if(document.artboards().size()!=1)
      throw std::invalid_argument("Multiple artboards require --artboard, --all-artboards or --batch."+available_boards(document));
    return {&document.artboards().front()};
  }
  for(const auto& selector:options.artboards) {
    const core::ArtboardIntent* match{};
    for(const auto& board:document.artboards()) if(selector==board.id.text()) { match=&board; break; }
    if(!match) for(const auto& board:document.artboards()) if(selector==board.name) {
      if(match) throw std::invalid_argument("Ambiguous artboard '"+selector+"'; use an ID."+available_boards(document));
      match=&board;
    }
    if(!match) throw std::invalid_argument("Unknown artboard '"+selector+"'."+available_boards(document));
    if(std::ranges::find(selected,match)==selected.end()) selected.push_back(match);
  }
  std::vector<const core::ArtboardIntent*> ordered;
  for(const auto& board:document.artboards())
    if(std::ranges::find(selected,&board)!=selected.end()) ordered.push_back(&board);
  return ordered;
}
void apply_encoding(core::RasterExportPreset& preset,const Options& options) {
  const auto require=[&](bool condition,std::string_view option) {
    if(!condition) throw std::invalid_argument(std::string(option)+" is incompatible with the selected format/encoding mode");
  };
  if(options.format) preset.format=*options.format;
  if(options.sizing) { preset.sizing=*options.sizing; preset.scale=options.scale; preset.exact_pixels=options.pixels; }
  if(options.bit_depth) {
    require(preset.format==core::OutputFormat::png || preset.format==core::OutputFormat::tiff,"--bit-depth");
    preset.bit_depth=*options.bit_depth;
  }
  if(options.jpeg_quality) { require(preset.format==core::OutputFormat::jpeg,"--jpeg-quality"); preset.jpeg_quality=*options.jpeg_quality; }
  if(options.png_compression) { require(preset.format==core::OutputFormat::png,"--png-compression"); preset.png_compression_level=*options.png_compression; }
  if(options.exr_compression || options.exr_full_float || options.exr_dwa_quality)
    require(preset.format==core::OutputFormat::exr,"EXR options");
  if(options.exr_compression) preset.exr_compression=*options.exr_compression;
  if(options.exr_full_float) preset.exr_full_float=*options.exr_full_float;
  if(options.exr_dwa_quality) {
    require(preset.exr_compression==core::ExrCompression::dwaa || preset.exr_compression==core::ExrCompression::dwab,"--exr-dwa-quality");
    preset.exr_dwa_compression_level=*options.exr_dwa_quality;
  }
  if(options.svg_raster_scale) { require(preset.format==core::OutputFormat::svg,"--svg-raster-scale"); preset.svg_raster_scale=*options.svg_raster_scale; }
  if(options.pixel_snap || options.antialiasing || options.upscale)
    require(core::raster_pixel_output(preset.format),"--pixel-snap / --antialiasing / --upscale");
  if(options.pixel_snap) preset.pixel_snap=*options.pixel_snap;
  if(options.antialiasing) preset.antialiasing=*options.antialiasing;
  if(options.upscale) preset.upscale=*options.upscale;
  if(options.sprite_sheet || options.sprite_columns || options.sprite_padding)
    require(preset.format==core::OutputFormat::png,"--sprite-sheet / --sprite-columns / --sprite-padding");
  if(options.sprite_sheet) preset.sprite_sheet=*options.sprite_sheet;
  if(options.sprite_columns) preset.sprite_columns=*options.sprite_columns;
  if(options.sprite_padding) preset.sprite_padding=*options.sprite_padding;
  if(options.video_container || options.video_bitrate)
    require(core::video_output_format(preset.format),"Video options");
  if(options.video_encoder || options.video_codec) {
    require(preset.format==core::OutputFormat::ffmpeg,"--video-encoder / --video-codec");
    require(options.video_encoder.has_value() && options.video_codec.has_value(),"--video-encoder and --video-codec must be supplied together");
    preset.ffmpeg.encoder=*options.video_encoder; preset.ffmpeg.codec=*options.video_codec;
  }
  if(options.av1_quality || options.av1_speed || options.video_bit_depth || options.av1_rate_control)
    require(preset.format==core::OutputFormat::av1,"AV1 options");
  if(options.av1_rate_control) preset.av1.rate_control=*options.av1_rate_control;
  if(options.av1_quality) {
    require(preset.av1.rate_control==core::Av1RateControl::constant_quality,"--av1-quality");
    preset.av1.quality=*options.av1_quality;
  }
  if(options.av1_speed) preset.av1.speed=*options.av1_speed;
  if(options.video_bit_depth) preset.av1.bit_depth=*options.video_bit_depth;
  if(options.video_container) {
    if(preset.format==core::OutputFormat::av1) {
      require(*options.video_container=="mp4" || *options.video_container=="webm","--video-container");
      preset.av1.container=*options.video_container=="mp4"?core::Av1Container::mp4:core::Av1Container::webm;
    } else preset.ffmpeg.container=*options.video_container;
  }
  if(options.video_bitrate) {
    if(preset.format==core::OutputFormat::av1) {
      require(preset.av1.rate_control==core::Av1RateControl::variable_bitrate ||
          preset.av1.rate_control==core::Av1RateControl::constant_bitrate,"--video-bitrate");
      preset.av1.bitrate_kbps=*options.video_bitrate;
    } else preset.ffmpeg.bitrate_kbps=*options.video_bitrate;
  }
  preset=core::canonical_output_preset(std::move(preset));
}
RenderTarget make_target(const core::Document& document,const core::ArtboardIntent& board,
    const core::RenderSetting& setting,const Options& options,const std::filesystem::path& input,
    const std::filesystem::path& working_directory,const application::OutputChannel* channel,bool several_channels) {
  RenderTarget target;
  target.artboard=board.id; target.setting=setting.id;
  target.artboard_name=board.name; target.setting_name=setting.name;
  target.values=core::render_setting_values(board,setting); target.request=setting.request;
  if(channel) { target.channel=channel->name; target.channel_data=channel->data; }
  apply_encoding(target.values.output_preset,options);
  if(options.filename) target.request.filename=*options.filename;
  if(options.channels) target.request.channels=*options.channels;
  if(options.collision) target.request.collision=*options.collision;
  if(options.frame) {
    target.request.frames=core::RenderFrameMode::current;
    target.start=*options.frame; target.end=*options.frame;
  } else {
    if(options.timeline) target.request.frames=core::RenderFrameMode::timeline;
    if(options.start) { target.request.frames=core::RenderFrameMode::custom;
      target.request.start=*options.start; target.request.end=*options.end; }
    if(target.request.frames==core::RenderFrameMode::current)
      throw std::invalid_argument("Saved Current Frame requires --frame or --frames (there is no CLI playhead)");
    if(options.step) target.request.step=*options.step;
    target.step=static_cast<std::int32_t>(target.request.step);
    target.start=static_cast<std::int32_t>(target.request.frames==core::RenderFrameMode::timeline?
        target.values.timeline.playback_start:target.request.start);
    target.end=static_cast<std::int32_t>(target.request.frames==core::RenderFrameMode::timeline?
        target.values.timeline.playback_end:target.request.end);
    target.numbered=!core::single_file_sequence(target.values.output_preset);
  }
  if(!core::valid_render_request(target.request)) throw std::invalid_argument("Invalid render request override");
  target.samples=application::output_frame_count({target.start,target.end,target.step});
  auto resolved=board; core::set_artboard_render_values(resolved,target.values);
  const auto& preset=target.values.output_preset;
  application::validate_output_preset(preset,core::artboard_background(resolved));
  const auto profile=resolved.settings.output_icc?core::OutputColorProfile(resolved.settings.output_icc):
      resolved.settings.output_profile.value_or(document.color.color_profile());
  application::validate_output_profile(preset,profile);
  const auto size=application::resolve_output_size(document,resolved,preset);
  target.width=size.width; target.height=size.height;
  if(core::sprite_sheet_output(preset) && target.request.frames!=core::RenderFrameMode::current) {
    try { (void)application::sprite_sheet_layout(target.samples,size.width,size.height,preset); }
    catch(const std::exception& error) { throw std::invalid_argument(error.what()); }
  }
  if(target.request.otio_sidecar) application::validate_otio_sidecar(preset,
      target.request.frames!=core::RenderFrameMode::current,{target.start,target.end,target.step});
  auto directory=options.output_directory.value_or(utf8_path(target.request.directory));
  if(directory.empty()) throw std::invalid_argument("No saved output directory; supply --output-dir");
  if(directory.is_relative()) directory=(options.output_directory?working_directory:input.parent_path())/directory;
  if(!std::filesystem::is_directory(directory))
    throw std::invalid_argument("Output directory must already exist: "+path_utf8(directory));
  directory=std::filesystem::canonical(directory);
  target.request.directory=path_utf8(directory);
  target.prefix=directory/ui::desktop::output_filename_stem(board.name,setting.name,target.request.filename,
      target.channel,several_channels);
  if(target.numbered) {
    for(unsigned i=0;i<target.samples;++i) {
      const auto frame=static_cast<std::int32_t>(std::int64_t(target.start)+std::int64_t(i)*target.step);
      target.destinations.push_back(application::output_frame_filename(target.prefix,frame,preset.format));
    }
  } else {
    auto destination=target.prefix; destination+="."+std::string(core::output_extension(preset));
    target.destinations.push_back(std::move(destination));
    // A sprite sheet's JSON frame data is a second file next to the image.
    if(core::sprite_sheet_output(preset) && target.request.frames!=core::RenderFrameMode::current) {
      auto frames=target.prefix; frames+=".json";
      target.destinations.push_back(std::move(frames));
    }
  }
  for(const auto& destination:target.destinations) if(std::filesystem::exists(destination)) {
    if(!std::filesystem::is_regular_file(destination))
      throw std::invalid_argument("Output destination is not a regular file: "+path_utf8(destination));
    if(target.request.collision==core::RenderCollision::stop)
      throw std::invalid_argument("Output destination exists: "+path_utf8(destination));
    if(target.request.otio_sidecar && target.request.collision!=core::RenderCollision::overwrite &&
        (target.request.collision==core::RenderCollision::skip || target.numbered))
      throw std::invalid_argument("OTIO sidecars cannot reference skipped media or collision-renamed image sequences: "+path_utf8(destination));
  }
  if(target.request.otio_sidecar) {
    auto sidecar=target.prefix; sidecar+=".otio";
    if(std::filesystem::exists(sidecar) || std::filesystem::is_symlink(sidecar))
      throw std::invalid_argument("OTIO sidecars never rename or skip an existing destination: "+path_utf8(sidecar));
  }
  return target;
}
}
RenderPlan plan_render(const core::Document& document,const Options& options,
    const std::filesystem::path& working_directory) {
  RenderPlan plan;
  plan.document=std::filesystem::absolute(options.document.is_absolute()?options.document:working_directory/options.document).lexically_normal();
  const auto boards=select_boards(document,options);
  std::vector<bool> matched(options.settings.size());
  unsigned settings{};
  for(const auto* board:boards) {
    std::vector<const core::RenderSetting*> chosen;
    for(std::size_t i=0;i<options.settings.size();++i) {
      const core::RenderSetting* found{};
      for(const auto& setting:board->render_settings)
        if(options.settings[i]==setting.id.text()) { found=&setting; break; }
      if(!found) for(const auto& setting:board->render_settings) if(options.settings[i]==setting.name) {
        if(found) throw std::invalid_argument("Ambiguous render setting '"+options.settings[i]+"' on "+board->name+
            "; use an ID: "+found->id.text()+", "+setting.id.text());
        found=&setting;
      }
      if(found) { matched[i]=true; chosen.push_back(found); }
    }
    const auto first=plan.targets.size();
    for(const auto& setting:board->render_settings) {
      const bool include=options.batch?setting.batch_selected:options.all_settings ||
          (options.settings.empty()?!setting.inactive:std::ranges::find(chosen,&setting)!=chosen.end());
      if(!include) continue;
      try {
        // One target per Material channel; an ordinary artboard renders once.
        auto request=setting.request;
        if(options.channels) request.channels=*options.channels;
        const auto channels=application::output_channels(document,board->id,request);
        if(channels.empty())
          plan.targets.push_back(make_target(document,*board,setting,options,plan.document,working_directory,nullptr,false));
        for(const auto& channel:channels) {
          plan.targets.push_back(make_target(document,*board,setting,options,plan.document,working_directory,
              &channel,channels.size()>1));
          plan.samples+=plan.targets.back().samples;
        }
        if(channels.empty()) plan.samples+=plan.targets.back().samples;
      }
      catch(const std::exception& error) { throw std::invalid_argument(board->name+" / "+setting.name+": "+error.what()); }
      if(++settings>32) throw std::invalid_argument("Output exceeds the 32-setting job limit");
    }
    if(!options.batch && plan.targets.size()==first)
      throw std::invalid_argument("No selected render setting belongs to artboard '"+board->name+"'; inspect the document for names and IDs");
  }
  for(std::size_t i=0;i<matched.size();++i) if(!matched[i])
    throw std::invalid_argument("Unknown render setting '"+options.settings[i]+"' in the selected artboards; use inspect --json");
  if(plan.targets.empty()) throw std::invalid_argument("The saved batch selection is empty; check artboards and settings in Render Settings and save the document");
  std::vector<std::filesystem::path> destinations;
  for(const auto& target:plan.targets) {
    destinations.insert(destinations.end(),target.destinations.begin(),target.destinations.end());
    if(target.request.otio_sidecar) {
      auto sidecar=target.prefix; sidecar+=".otio";
      destinations.push_back(std::move(sidecar));
    }
  }
  application::validate_output_destinations(destinations);
  if(options.report) {
    const auto path=options.report->is_absolute()?*options.report:working_directory/ *options.report;
    if(!std::filesystem::is_directory(path.parent_path()) || std::filesystem::exists(path))
      throw std::invalid_argument("Report requires an existing parent directory and a new filename: "+path_utf8(path));
    destinations.push_back(std::filesystem::canonical(path.parent_path())/path.filename());
    application::validate_output_destinations(destinations);
  }
  return plan;
}
}
