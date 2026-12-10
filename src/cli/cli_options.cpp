#include "cli_options.hpp"
#include "vecto/application/output_channels.hpp"
#include <array>
#include <charconv>
#include <cmath>
#include <stdexcept>
#include <unordered_set>

namespace vecto::cli {
namespace {
[[noreturn]] void invalid(std::string_view option,std::string_view reason) {
  throw std::invalid_argument(std::string(option)+": "+std::string(reason));
}
template<class T> T number(std::string_view text,std::string_view option,T minimum,T maximum) {
  T value{};
  const auto result=std::from_chars(text.data(),text.data()+text.size(),value);
  if(result.ec!=std::errc{} || result.ptr!=text.data()+text.size() ||
      !std::isfinite(static_cast<double>(value)) || value<minimum || value>maximum)
    invalid(option,"invalid numeric value or value outside its supported range");
  return value;
}
core::OutputFormat format_value(std::string_view text) {
  for(const auto value:{core::OutputFormat::png,core::OutputFormat::jpeg,core::OutputFormat::exr,
      core::OutputFormat::svg,core::OutputFormat::av1,core::OutputFormat::tiff,
      core::OutputFormat::ffmpeg,core::OutputFormat::pdf})
    if(core::output_format_name(value)==text) return value;
  invalid("--format","expected png, jpeg, exr, svg, av1, tiff, ffmpeg or pdf");
}
core::ExrCompression compression_value(std::string_view text) {
  for(const auto value:{core::ExrCompression::none,core::ExrCompression::rle,core::ExrCompression::zip,
      core::ExrCompression::zips,core::ExrCompression::piz,core::ExrCompression::pxr24,
      core::ExrCompression::b44,core::ExrCompression::b44a,core::ExrCompression::dwaa,core::ExrCompression::dwab})
    if(core::exr_compression_name(value)==text) return value;
  invalid("--exr-compression","unsupported compression name");
}

// GAME-043: export-character FILE [--character NAME_OR_ID ...|--all] [--output-dir PATH]
// [--overwrite] [--dry-run] [--json] [--report PATH]; D12: [--exclude ROW ...] [--no-json]
// [--no-binary] [--check].
Options parse_character_options(std::span<const std::string_view> arguments) {
  Options result;
  result.command = Command::export_character;
  std::unordered_set<std::string_view> seen;
  bool positional_only{};
  for (std::size_t i = 1; i < arguments.size(); ++i) {
    const auto option = arguments[i];
    if (!positional_only && option == "--") {
      positional_only = true;
      continue;
    }
    if (!positional_only && (option == "--help" || option == "-h")) {
      result.command = Command::help;
      return result;
    }
    if (positional_only || !option.starts_with('-')) {
      if (!result.document.empty()) invalid(option, "only one input document is accepted");
      result.document = utf8_path(option);
      continue;
    }
    const bool repeatable = option == "--character" || option == "--exclude";
    if (!repeatable && !seen.insert(option).second) invalid(option, "option supplied more than once");
    if (option == "--all") {
      result.all_characters = true;
      continue;
    }
    if (option == "--overwrite") {
      result.overwrite = true;
      continue;
    }
    if (option == "--dry-run") {
      result.dry_run = true;
      continue;
    }
    if (option == "--json") {
      result.json = true;
      continue;
    }
    // D12: the bridge export's json, binary and check options.
    if (option == "--no-json") {
      result.character_json = false;
      continue;
    }
    if (option == "--no-binary") {
      result.character_binary = false;
      continue;
    }
    if (option == "--check") {
      result.check = true;
      continue;
    }
    if (!repeatable && option != "--output-dir" && option != "--report")
      invalid(option, "unknown option for export-character; use --help");
    if (++i == arguments.size() || arguments[i].empty() || arguments[i].starts_with("--"))
      invalid(option, "requires a value");
    const auto value = arguments[i];
    if (option == "--character") result.characters.emplace_back(value);
    else if (option == "--exclude") result.exclude.emplace_back(value);  // D12
    else if (option == "--output-dir") result.output_directory = utf8_path(value);
    else result.report = utf8_path(value);
  }
  if (result.document.empty()) invalid("document", "an input .vecto file is required");
  if (result.all_characters && !result.characters.empty()) invalid("--all", "conflicts with --character");
  if (result.dry_run && (result.report || result.overwrite))
    invalid("--dry-run", "writes nothing; use --json for the preflight report");
  if (!result.character_json && !result.character_binary)
    invalid("--no-json", "conflicts with --no-binary: at least one character file is written");
  if (result.check && result.dry_run) invalid("--check", "conflicts with --dry-run: a check renders the export");
  if (result.check && (result.overwrite || result.output_directory))
    invalid("--check", "writes no character files; drop --overwrite and --output-dir");
  return result;
}
}
std::filesystem::path utf8_path(std::string_view value) {
  return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(value.data()),value.size()));
}
std::string path_utf8(const std::filesystem::path& path) {
  const auto value=path.u8string();
  return {reinterpret_cast<const char*>(value.data()),value.size()};
}
Options parse_options(std::span<const std::string_view> arguments) {
  Options result;
  if(arguments.empty()) return result;
  if(arguments.front()=="--help" || arguments.front()=="-h" || arguments.front()=="help") return result;
  if(arguments.front()=="inspect") result.command=Command::inspect;
  else if(arguments.front()=="render") result.command=Command::render;
  else if(arguments.front()=="export-character") return parse_character_options(arguments);
  else invalid(arguments.front(),"expected inspect, render or export-character; use --help");
  std::unordered_set<std::string_view> seen;
  bool positional_only{};
  for(std::size_t i=1;i<arguments.size();++i) {
    const auto option=arguments[i];
    if(!positional_only && option=="--") { positional_only=true; continue; }
    if(!positional_only && (option=="--help" || option=="-h")) { result.command=Command::help; return result; }
    if(positional_only || !option.starts_with('-')) {
      if(!result.document.empty()) invalid(option,"only one input document is accepted");
      result.document=utf8_path(option); continue;
    }
    if(option!="--artboard" && option!="--render-setting" && !seen.insert(option).second)
      invalid(option,"option supplied more than once");
    if(option=="--json") { result.json=true; continue; }
    if(result.command==Command::inspect) invalid(option,"inspect accepts only the document and --json");
    if(option=="--all-artboards") { result.all_artboards=true; continue; }
    if(option=="--all-render-settings") { result.all_settings=true; continue; }
    if(option=="--batch") { result.batch=true; continue; }
    if(option=="--dry-run") { result.dry_run=true; continue; }
    constexpr std::array valued{"--artboard","--render-setting","--frame","--frames","--step",
      "--output-dir","--filename","--format","--scale","--width","--height","--existing",
      "--bit-depth","--jpeg-quality","--png-compression","--exr-compression","--exr-precision",
      "--exr-dwa-quality","--svg-raster-scale","--pixel-snap","--antialiasing","--upscale",
      "--sprite-sheet","--sprite-columns","--sprite-padding","--channels",
      "--video-container","--video-encoder","--video-codec",
      "--video-bitrate","--av1-quality","--av1-speed","--video-bit-depth","--av1-rate-control",
      "--report","--progress"};
    bool known{};
    for(const auto* candidate:valued) if(option==candidate) known=true;
    if(!known) invalid(option,"unknown option; use --help");
    if(++i==arguments.size() || arguments[i].empty() || arguments[i].starts_with("--"))
      invalid(option,"requires a value");
    const auto value=arguments[i];
    const auto integer=[&](std::uint32_t low,std::uint32_t high) { return number(value,option,low,high); };
    if(option=="--artboard") result.artboards.emplace_back(value);
    else if(option=="--render-setting") result.settings.emplace_back(value);
    else if(option=="--frame") result.frame=number<std::int32_t>(value,option,-1000000000,1000000000);
    else if(option=="--frames") {
      if(value=="timeline") result.timeline=true;
      else {
        const auto separator=value.find(':');
        if(separator==std::string_view::npos) invalid(option,"expected START:END or timeline");
        result.start=number<std::int32_t>(value.substr(0,separator),option,-1000000000,1000000000);
        result.end=number<std::int32_t>(value.substr(separator+1),option,-1000000000,1000000000);
        if(*result.end<*result.start) invalid(option,"end precedes start");
      }
    } else if(option=="--step") result.step=number<std::int32_t>(value,option,1,1000000000);
    else if(option=="--output-dir") result.output_directory=utf8_path(value);
    else if(option=="--filename") result.filename=value;
    else if(option=="--channels") {
      result.channels=application::parse_output_channel_list(value);
      if(!result.channels) invalid(option,"expected all or comma-separated channel names (up to 64)");
    }
    else if(option=="--report") result.report=utf8_path(value);
    else if(option=="--format") result.format=format_value(value);
    else if(option=="--scale" || option=="--width" || option=="--height") {
      if(result.sizing) invalid(option,"--scale, --width and --height are mutually exclusive");
      if(option=="--scale") { result.sizing=core::OutputSizing::scale; result.scale=number(value,option,.01,8.0); }
      else { result.sizing=option=="--width"?core::OutputSizing::exact_width:core::OutputSizing::exact_height;
        result.pixels=integer(1,16384); }
    } else if(option=="--existing") {
      if(value=="stop") result.collision=core::RenderCollision::stop;
      else if(value=="rename") result.collision=core::RenderCollision::rename;
      else if(value=="skip") result.collision=core::RenderCollision::skip;
      else if(value=="overwrite") result.collision=core::RenderCollision::overwrite;
      else invalid(option,"expected stop, rename, skip or overwrite");
    } else if(option=="--bit-depth") {
      result.bit_depth=integer(8,16);
      if(*result.bit_depth!=8 && *result.bit_depth!=16) invalid(option,"expected 8 or 16");
    } else if(option=="--jpeg-quality") result.jpeg_quality=integer(1,100);
    else if(option=="--png-compression") result.png_compression=integer(0,9);
    else if(option=="--exr-compression") result.exr_compression=compression_value(value);
    else if(option=="--exr-precision") {
      if(value!="half" && value!="float") invalid(option,"expected half or float");
      result.exr_full_float=value=="float";
    } else if(option=="--exr-dwa-quality") result.exr_dwa_quality=number(value,option,1.0,500.0);
    else if(option=="--svg-raster-scale") result.svg_raster_scale=number(value,option,.25,8.0);
    else if(option=="--pixel-snap") {
      if(value=="off") result.pixel_snap=core::PixelSnap::off;
      else if(value=="groups") result.pixel_snap=core::PixelSnap::groups;
      else if(value=="objects") result.pixel_snap=core::PixelSnap::objects;
      else invalid(option,"expected off, groups or objects");
    } else if(option=="--antialiasing") {
      if(value!="on" && value!="off") invalid(option,"expected on or off");
      result.antialiasing=value=="on";
    } else if(option=="--upscale") result.upscale=integer(1,core::kMaximumOutputUpscale);
    else if(option=="--sprite-sheet") {
      if(value!="on" && value!="off") invalid(option,"expected on or off");
      result.sprite_sheet=value=="on";
    } else if(option=="--sprite-columns") result.sprite_columns=integer(0,core::kMaximumSpriteColumns);
    else if(option=="--sprite-padding") result.sprite_padding=integer(0,core::kMaximumSpritePadding);
    else if(option=="--video-container") result.video_container=value;
    else if(option=="--video-encoder") result.video_encoder=value;
    else if(option=="--video-codec") result.video_codec=value;
    else if(option=="--video-bitrate") result.video_bitrate=integer(1,1000000);
    else if(option=="--av1-quality") result.av1_quality=integer(0,63);
    else if(option=="--av1-speed") result.av1_speed=integer(0,8);
    else if(option=="--video-bit-depth") {
      result.video_bit_depth=integer(8,12);
      if(*result.video_bit_depth!=8 && *result.video_bit_depth!=10 && *result.video_bit_depth!=12)
        invalid(option,"expected 8, 10 or 12");
    } else if(option=="--av1-rate-control") {
      if(value=="quality") result.av1_rate_control=core::Av1RateControl::constant_quality;
      else if(value=="vbr") result.av1_rate_control=core::Av1RateControl::variable_bitrate;
      else if(value=="cbr") result.av1_rate_control=core::Av1RateControl::constant_bitrate;
      else if(value=="lossless") result.av1_rate_control=core::Av1RateControl::lossless;
      else invalid(option,"expected quality, vbr, cbr or lossless");
    } else if(option=="--progress") {
      if(value!="jsonl") invalid(option,"expected jsonl");
      result.progress_jsonl=true;
    }
  }
  if(result.document.empty()) invalid("document","an input .vecto file is required");
  if(result.batch && (result.all_artboards || result.all_settings || !result.artboards.empty() || !result.settings.empty()))
    invalid("--batch","cannot be combined with explicit artboard or render-setting selectors");
  if(result.all_artboards && !result.artboards.empty()) invalid("--all-artboards","conflicts with --artboard");
  if(result.all_settings && !result.settings.empty()) invalid("--all-render-settings","conflicts with --render-setting");
  if(result.frame && (result.timeline || result.start)) invalid("--frame","conflicts with --frames");
  if(result.frame && result.step) invalid("--frame","conflicts with --step");
  if(result.json && result.command==Command::render && !result.dry_run)
    invalid("--json","use --progress jsonl for rendering; --json applies to inspect and --dry-run");
  if(result.dry_run && (result.report || result.progress_jsonl))
    invalid("--dry-run","use --json for a plan; reports and progress require rendering");
  return result;
}
std::string_view help_text() noexcept {
  return R"(Usage:
  vecto-cli inspect FILE [--json]
  vecto-cli render FILE [selection] [overrides] [automation]
  vecto-cli export-character FILE [--character NAME_OR_ID ...|--all] [options]

Selection (exact, case-sensitive names or IDs):
  --artboard NAME_OR_ID         Repeat to select artboards
  --all-artboards               Select every artboard
  --render-setting NAME_OR_ID   Repeat within selected artboards
  --all-render-settings         Select every setting on selected artboards
  --batch                      Saved checked artboards AND their checked settings
  Without selectors: the only artboard, using its saved active setting.
  --batch conflicts with explicit selectors. Multiple artboards require selection.

Transient overrides (input document is never saved):
  --frame N                    One still frame, without a numbered suffix
  --frames START:END|timeline   Inclusive sequence; inherit each setting's Step
  --step N                     Positive frame increment (not with --frame)
  --output-dir PATH            Existing output directory, relative to current directory
  --filename STEM              {artboard}, {setting} and {channel}; suffix/extension automatic
  --channels all|NAME[,NAME]   Material artboards: channels to write, one file each;
                               several without {channel} append _{channel}
  --format FORMAT              png|jpeg|exr|svg|tiff|pdf|av1|ffmpeg
  --scale N | --width N | --height N   Aspect-preserving output sizing
  --existing stop|rename|skip|overwrite   Skip leaves existing files unverified
  --bit-depth 8|16             PNG/TIFF integer depth
  --jpeg-quality 1..100        JPEG quality
  --png-compression 0..9       PNG compression
  --exr-compression NAME       none|rle|zip|zips|piz|pxr24|b44|b44a|dwaa|dwab
  --exr-precision half|float   EXR sample precision
  --exr-dwa-quality 1..500     EXR DWAA/DWAB compression level
  --svg-raster-scale .25..8    SVG raster fallback scale
  --pixel-snap off|groups|objects  Raster: move pieces onto whole output pixels
  --antialiasing on|off        Raster: off renders hard pixel edges
  --upscale 1..16              Raster: enlarge the frame by whole pixels
  --sprite-sheet on|off        PNG ranges: one sheet plus JSON frame data
  --sprite-columns 0..1024     Sprite sheet columns; 0 is a near-square grid
  --sprite-padding 0..64       Transparent pixels around and between frames
  --video-container NAME      AV1: webm|mp4; FFmpeg: saved supported containers
  --video-encoder NAME        FFmpeg encoder (pair with --video-codec)
  --video-codec NAME          FFmpeg codec (pair with --video-encoder)
  --video-bitrate N           Video bitrate in kbps
  --av1-rate-control MODE     quality|vbr|cbr|lossless
  --av1-quality 0..63         AV1 constant-quality level
  --av1-speed 0..8            AV1 encoder speed
  --video-bit-depth 8|10|12    AV1 sample depth

Automation:
  --dry-run [--json]          Metadata plan only; no resource/GPU/codec qualification
  --progress jsonl           JSON Lines progress and terminal result on stdout
  --report PATH              Additional final JSON audit report, no overwrite
  --help                     Show this help

Saved Current Frame requires --frame or --frames. Saved relative output paths
resolve from the document directory. Limit: 32 settings per job.
Exit status: 0 success (including unverified skips), 2 arguments/planning/load,
3 render/resource/publication failure, 130 cancellation. Diagnostics use stderr.

Game Characters (export-character): the document's defined characters, with
each one's saved Game Export settings (Output Name, Atlas Scale, Padding):
  --character NAME_OR_ID       Repeat to select characters (root name or ID)
  --all                        Every defined character in the document
  Without selectors: the only defined character.
  --exclude ROW                Repeat to leave a report row out (row ID, object
                               ID or exact name), as the window's check boxes do
  --output-dir PATH            Existing folder; default: the document's folder
  --overwrite                  Replace existing <name>.vchar.json, .vchar and atlas
  --no-json                    Do not write <name>.vchar.json
  --no-binary                  Do not write <name>.vchar; the atlas is always written
  --dry-run                    Report rows only; nothing is rendered or written
  --check                      Render and run the runtime check; write no files
  --json                       One JSON result object on stdout
  --report PATH                Also save the JSON result to a new file
Exit status: 0 every character exported (dry run: exportable; check: passed),
2 arguments/planning/load, 3 render/publication failure or runtime check not
passed, 4 Refused rows blocked a character (the others are still exported),
130 cancellation.
)";
}
}
