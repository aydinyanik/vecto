#pragma once
#include "file_browser_dialog.hpp"
#include "vecto/core/compact_image_pixels.hpp"
#include "product_dialog.hpp"
#include "clipboard_image.hpp"
#include "image_link_job.hpp"
#include "image_sequence_controls.hpp"
#include "image_source_controls.hpp"
#include "vecto/application/image_sequence.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "gltf_controls.hpp"
#include "splat_controls.hpp"
#include "vecto/core/gltf_source.hpp"
#include "vecto/core/gltf_frame.hpp"
#include "property_reset.hpp"
#include "video_timing_controls.hpp"
#include "reference_path_field.hpp"
#include "attribute_group_header.hpp"
#include "attribute_help.hpp"
#include "object_context_menu.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/depth_ai_analysis.hpp"
#include "vecto/core/optical_flow_analysis.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/reference_commands.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/render_pass_placement.hpp"
#include <QtCore/QStringList>
#include <QtCore/QTimer>
#include <QtCore/QFileSystemWatcher>
#include <QtCore/QFileInfo>
#include <QtGui/QKeyEvent>
#include <QtGui/QClipboard>
#include <QtWidgets/QApplication>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QVBoxLayout>
#include <functional>
#include <algorithm>
#include <unordered_set>
#include <filesystem>
#include <optional>

namespace vecto::ui::windows {
class ImageControls final : public QScrollArea {
 public:
  ImageControls(core::EditorServices& editor, std::function<void()> changed, std::function<void()> preview,
                std::function<void(QString)> error, QWidget* parent = nullptr)
      : QScrollArea(parent), editor_(editor), changed_(std::move(changed)), error_(std::move(error)) {
    setObjectName("imageAttributes");
    setFrameShape(QFrame::NoFrame);setWidgetResizable(true);
    auto* contents=new QWidget;setWidget(contents);
    auto* layout = new QVBoxLayout(contents);
    layout->setSizeConstraint(QLayout::SetMinAndMaxSize);
    layout->addWidget(new AttributeGroupTitle(QStringLiteral("Source"), contents));
    path_ = new ReferencePathField; layout->addWidget(path_);
    path_->browse = [this] { relink_selected(); };
    path_->commit = [this](const QString& input) {
      QString message; bool relative{};
      const auto locator = ReferencePathField::resolve(input, editor_.references.document_path(), message, relative);
      if (locator.empty()) { path_->error(message); return; }
      auto images = selected();
      for (auto& image : images) { image.locator = locator; image.relative_path = relative; image.original.reset(); }
      start(std::move(images), true, false, "Relink Image");
    };
    info_ = new QLabel; info_->setWordWrap(true); info_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    info_->setAccessibleName("Linked media source and status"); layout->addWidget(info_);
    // Source commands share one left-packed row under the link status.
    auto* commands = new QHBoxLayout; commands->setContentsMargins(0, 0, 0, 0); layout->addLayout(commands);
    auto* update = new QPushButton("Update Media"); update->setObjectName("updateImage");
    connect(update,&QPushButton::clicked,this,[this] { update_selected(); }); commands->addWidget(update);
    auto* relink = new QPushButton("Relink Media…"); relink->setObjectName("relinkImage");
    connect(relink,&QPushButton::clicked,this,[this] { relink_selected(); }); commands->addWidget(relink);
    commands->addStretch(1);
    data_source_ = new ImageSourceControls(editor_, changed_, error_, contents); layout->addWidget(data_source_);
    timing_title_ = new AttributeGroupTitle(QStringLiteral("Timing"), contents); layout->addWidget(timing_title_);
    timing_ = new VideoTimingControls(editor_, changed_, preview, error_); layout->addWidget(timing_);
    gltf_ = new GltfControls(editor_, changed_, preview, error_, contents); layout->addWidget(gltf_);
    splat_ = new SplatControls(editor_, changed_, preview, error_, contents); layout->addWidget(splat_);
    interpretation_title_ = new AttributeGroupTitle(QStringLiteral("Interpretation"), contents);
    layout->addWidget(interpretation_title_);
    auto* interpretation = new QHBoxLayout; interpretation->setContentsMargins(0, 0, 0, 0);
    auto* input_label = input_label_ = new QLabel(QStringLiteral("Interpretation")); interpretation->addWidget(input_label);
    input_ = new QComboBox; input_->setObjectName("imageInputSpace"); input_label->setBuddy(input_);
    input_->setAccessibleName("Image source interpretation");
    input_->addItems({"Automatic", "Assign sRGB", "Assign linear sRGB"}); interpretation->addWidget(input_, 1);
    layout->addLayout(interpretation);
    initialize_property(input_, static_cast<int>(core::ImageIntent{}.input_space));
    connect(input_,qOverload<int>(&QComboBox::activated),this,[this](int index) {
      auto images = selected();
      for (auto& image : images) image.input_space = static_cast<core::ImageInputSpace>(index);
      start(std::move(images),false,false,"Assign Image Interpretation");
    });
    // Automatic follows the alpha type the file declares.
    auto* alpha_row = new QHBoxLayout; alpha_row->setContentsMargins(0, 0, 0, 0);
    alpha_label_ = new QLabel(QStringLiteral("Alpha")); alpha_row->addWidget(alpha_label_);
    alpha_label_->setMinimumWidth(input_label->sizeHint().width());  // Both choices share one column.
    alpha_ = new QComboBox; alpha_->setObjectName("ImageAlpha"); alpha_label_->setBuddy(alpha_);
    alpha_->setAccessibleName("Image alpha interpretation");
    alpha_->addItems({"Automatic", "Straight", "Premultiplied", "Ignore"}); alpha_row->addWidget(alpha_, 1);
    layout->addLayout(alpha_row);
    initialize_property(alpha_, static_cast<int>(core::ImageIntent{}.alpha));
    connect(alpha_,qOverload<int>(&QComboBox::activated),this,[this](int index) {
      auto images = selected();
      for (auto& image : images) image.alpha = static_cast<core::ImageAlpha>(index);
      start(std::move(images),false,false,"Assign Image Alpha");
    });
    // Render passes (AOVs) of a multichannel EXR; hidden for single-pass sources.
    auto* pass_row = new QHBoxLayout; pass_row->setContentsMargins(0, 0, 0, 0);
    pass_label_ = new QLabel(QStringLiteral("Pass")); pass_row->addWidget(pass_label_);
    pass_label_->setMinimumWidth(input_label->sizeHint().width());
    pass_ = new QComboBox; pass_->setObjectName("ImagePass"); pass_label_->setBuddy(pass_);
    pass_->setAccessibleName("Image render pass"); pass_row->addWidget(pass_, 1);
    layout->addLayout(pass_row);
    connect(pass_,qOverload<int>(&QComboBox::activated),this,[this](int index) {
      if (index < 0) return;
      const auto name = pass_->itemData(index).toString().toUtf8().toStdString();
      auto images = selected();
      for (auto& image : images) image.pass = name;
      start(std::move(images),false,false,"Assign Image Pass");
    });
    sequence_ = new ImageSequenceControls({
        .images = [this] { return sequence_images(editor_.session.inspected_selection().ordered); },
        .edit = [this](std::vector<core::ImageIntent> images, std::string label) { edit_sequences(std::move(images), std::move(label)); },
        .update = [this] { update_sequences(editor_.session.inspected_selection().ordered); },
        .single_frame = [this] { use_single_frame(editor_.session.inspected_selection().ordered); },
        .busy = [this] { return busy_; }}, contents);
    layout->addWidget(sequence_);
    native_ = new QPushButton("Reset to Native Size"); native_->setObjectName("nativeImageSize");
    connect(native_,&QPushButton::clicked,this,[this] {
      const auto result = editor_.images.reset_image_native_size();
      if (!result.ok) error_(QString::fromStdString(result.message)); else changed_();
    });
    // Only the image becomes pixels; whatever sits below it in the hierarchy stays live.
    rasterize_ = new QPushButton("Rasterize Image"); rasterize_->setObjectName("rasterizeImage");
    rasterize_->setToolTip("Replace the image with a Paint Layer of its pixels at the current frame; "
                           "its children, Styles, transform and animation stay live");
    connect(rasterize_,&QPushButton::clicked,this,[this] {
      const auto result = rasterize_images(editor_);
      if (!result.ok) error_(QString::fromStdString(result.message)); else changed_();
    });
    apply_scale_ = new QPushButton("Apply Scale"); apply_scale_->setObjectName("applyImageScale");
    bind_attribute_help(apply_scale_, QStringLiteral("canvas.selection.apply_scale"));
    connect(apply_scale_,&QPushButton::clicked,this,[this] {
      const auto result = apply_scale(editor_);
      if (!result.ok) error_(QString::fromStdString(result.message)); else changed_();
    });
    auto* conversions = new QHBoxLayout; conversions->setContentsMargins(0, 0, 0, 0);
    conversions->addWidget(native_); conversions->addWidget(rasterize_); conversions->addWidget(apply_scale_);
    conversions->addStretch(1);
    layout->addLayout(conversions); layout->addStretch();
    timer_.setInterval(20); connect(&timer_,&QTimer::timeout,this,[this] { poll(); });
    connect(&watcher_,&QFileSystemWatcher::fileChanged,this,[this](const QString& path) {
      health_[path.toStdString()] = "Source changed or missing — Update Image or Relink to accept";
      for(const auto& image:editor_.session.document().raster.images()) if(image.gltf_source)
        for(const auto& dependency:image.gltf_source->dependencies) if(dependency==path.toStdString())
          health_[image.locator]="Source dependency changed or missing — Update or Relink to accept";
      retry_changed_sources();
      refresh();
    });
    // A failed source that reappears in its folder (restored, copied back) is read again.
    connect(&watcher_,&QFileSystemWatcher::directoryChanged,this,[this](const QString&) { retry_changed_sources(); });
    timer_.start();
  }
  // The still image formats image_io decodes; Import Scans offers only these.
  static QStringList still_image_patterns() {
    return {"*.png","*.jpg","*.jpeg","*.exr","*.tga","*.dds","*.tif","*.tiff"};
  }
  static QString still_image_filter() {
    return QStringLiteral("Images (%1)").arg(still_image_patterns().join(' '));
  }
  // The linked media Place and window drops accept; a recording take is matched by name.
  static QStringList media_patterns() {
    return still_image_patterns() << QStringList{"*.glb","*.gltf","*.ply","*.spz","*.splat"
#ifdef VECTO_VIDEO_MEDIA
        ,"*.webm","*.mp4","*.mov","*.mkv","*.avi","*.ivf","*.m4v","*.ogv","*.mpeg","*.mpg","*.mxf","*.mts","*.m2ts","take.json"
        ,"*.wav","*.wave","*.flac","*.ogg","*.oga","*.opus"
#endif
    };
  }
  // File › Place and drops also accept SVG artwork and layered Photoshop documents;
  // relinking keeps to linked media.
  static QStringList place_patterns() { return media_patterns() << "*.svg" << "*.svgz" << "*.psd" << "*.psb"; }
  static QString filter(bool svg = false) {
    const auto patterns = (svg ? place_patterns() : media_patterns()).join(' ');
#ifdef VECTO_VIDEO_MEDIA
    return QStringLiteral("%1 (%2);;All files (*)")
        .arg(svg ? QStringLiteral("Images, video, audio and SVG") : QStringLiteral("Images, video and audio"), patterns);
#else
    return QStringLiteral("%1 (%2)").arg(svg ? QStringLiteral("CG Images and SVG") : QStringLiteral("CG Images"), patterns);
#endif
  }
  // `reference`: Place Reference (a locked Guide at the artboard's bottom, half opaque).
  void place_paths(const QStringList& paths, core::CreationMode mode, const QString& name = {}, bool reference = false) {
    std::vector<core::ImageIntent> requests;
    for (const auto& path : paths) {
      core::ImageIntent image;
      const auto utf8 = path.toUtf8();
      const auto source = std::filesystem::path(std::u8string(utf8.begin(),utf8.end()));
      const auto absolute = std::filesystem::absolute(source).lexically_normal().u8string();
      image.locator.assign(absolute.begin(),absolute.end());
      image.name = source.filename().empty() ? "Image" :
          path.section('/',-1).section('\\',-1).toStdString();
      if (!name.isEmpty()) image.name = name.toUtf8().toStdString();
      requests.push_back(std::move(image));
    }
    // A multichannel EXR with light passes is placed as a Render Passes group (PASS-001).
    mode_ = mode; reference_ = reference; start(std::move(requests),true,true,"Place Media",!reference);
  }
  void paste_clipboard_image() {
    if (busy_ || editor_.session.transaction_active()) { error_("Finish the active edit or image import first"); return; }
    const auto* mime = QApplication::clipboard()->mimeData();
    if (!mime) return;
    QString error;
    auto source = clipboard_image_source(*mime, error);
    if (!source) { error_(std::move(error)); return; }
    mode_ = core::CreationMode::normal; reference_ = false;
    job_attempts_.clear(); job_stamps_.clear(); job_shown_ = shown_;
    begin_job(true, "Paste Image", "Linked media", "Preparing linked media…");
    job_.start({}, false, published(), false, {}, std::move(source));
  }
  void update_selected() { start(selected(),true,false,"Update Image"); }
  // Image sequences (PASS-002), also for the Render Passes group's Object tab.
  [[nodiscard]] std::vector<core::ImageIntent> sequence_images(const std::vector<core::Uuid>& selection) const {
    return selected_sequence_images(editor_.session.document(), selection);
  }
  [[nodiscard]] bool sequence_busy() const { return busy_; }
  void edit_sequences(std::vector<core::ImageIntent> images, std::string label) {
    start(std::move(images), false, false, std::move(label));
  }
  void update_sequences(const std::vector<core::Uuid>& selection) {
    start(sequence_images(selection), true, false, "Update Image");
  }
  // Each selected sequence becomes a still of the frame at the playhead. Hidden passes only read
  // the file, as a Render Passes group's utility passes decode once shown.
  void use_single_frame(const std::vector<core::Uuid>& selection) {
    const auto& document = editor_.session.document();
    const double seconds = editor_.timeline.current_frame() / document.timeline().fps;
    std::vector<core::ImageIntent> stills;
    std::vector<core::Uuid> undecoded;
    try {
      for (const auto& image : sequence_images(selection)) {
        if (core::image_pass_deferred(document, image)) undecoded.push_back(image.id);
        stills.push_back(image_sequence_still_at(document, image, seconds));
      }
    } catch (const std::exception& failure) {
      error_(QString::fromUtf8(failure.what()));
      return;
    }
    start(std::move(stills), true, false, "Single Frame", false, std::move(undecoded));
  }
  void relink_selected() {
    auto images = selected(); if (images.empty()) return;
    const bool sequences = std::ranges::all_of(images, [](const auto& image) {
      return image.video && image.video->editorial && image.video->editorial->sequence;
    });
    const bool timed = std::ranges::any_of(images, [](const auto& image) { return image.video.has_value(); });
    const auto path = sequences
        ? run_file_browser(this,{.mode=FileBrowserMode::folder,.title=QStringLiteral("Relink image sequence folder")})
        : run_file_browser(this,{.mode=FileBrowserMode::open,.title=QStringLiteral("Relink selected media"),.filters=QString(timed
            ? "Linked media (*.mp4 *.mov *.webm *.wav *.wave *.flac *.ogg *.oga *.opus *.m4a);;All files (*)" : filter())});
    if (path.isEmpty()) return;
    for (auto& image : images) { image.locator = path.toUtf8().toStdString(); image.original.reset(); }
    start(std::move(images),true,false,"Relink Image");
  }
  // Resource preparation is document work, even while another inspector is active.
  void sync_sources() {
    const auto& document = editor_.session.document();
    const auto generation = editor_.session.document_session_generation();
    const auto history = editor_.session.history_revision();
    const auto mutation = document.mutation_revision();
    if (sources_synced_ && sources_generation_ == generation && sources_history_ == history &&
        sources_mutation_ == mutation) return;
    const bool new_session = !sources_synced_ || sources_generation_ != generation;
    sources_synced_ = true;
    sources_generation_ = generation; sources_history_ = history; sources_mutation_ = mutation;
    if (!timer_.isActive()) timer_.start();
    // Reopening the same document drops runtime sources but preserves its UUID.
    // Failed/finished load attempts belong to a session, not the persisted identity.
    if (new_session || document_ != document.id()) {
      document_ = document.id(); health_.clear(); attempted_.clear(); video_revisions_.clear(); passes_.clear();
      video_content_revisions_.clear();
      failed_sources_.clear(); retry_.clear(); failed_shown_.reset();
      if (!watcher_.files().empty()) watcher_.removePaths(watcher_.files());
      if (!watcher_.directories().empty()) watcher_.removePaths(watcher_.directories());
      if (busy_) job_.cancel();
      audio_job_.cancel();
      reload_ = !document.raster.images().empty();
    }
    std::size_t shown = 0;
    for (const auto& image : document.raster.images()) {
      const auto path = QString::fromStdString(image.locator);
      if (!watcher_.files().contains(path)) watcher_.addPath(path);
      if(image.gltf_source) for(const auto& dependency:image.gltf_source->dependencies) {
        const auto resource=QString::fromStdString(dependency);
        if(!watcher_.files().contains(resource))watcher_.addPath(resource);
      }
      if (core::image_pass_deferred(document, image)) continue;  // Decoded once shown or referenced.
      const auto attempt = image.id.text() + ":" + core::image_content_key(image);
      shown = shown * 1099511628211ull ^ std::hash<std::string>{}(attempt);
      // Cached pixels are shared by content; each pasted clip still needs its runtime source.
      const bool missing_video = (image.streamed || (image.video && !core::is_editorial_audio(image))) &&
          !image.video_source;
      const bool missing_audio = core::is_editorial_audio(image) && !image.audio_source && !image.audio_pending;
      // A scene or capture whose last read failed waits for its file to change
      // (retry_changed_sources) instead of being read again after every load.
      const auto pixels = editor_.frame.image_pixels(image);
      const bool missing_scene = ((image.gltf && !image.gltf_source) || (image.splat && !image.splat_source)) &&
          !(pixels && load_failed(*pixels));
      if ((missing_video || missing_audio || missing_scene || !pixels) && !attempted_.contains(attempt)) reload_ = true;
    }
    // A batch that failed as a whole (over the memory budget) is tried again once the shown
    // images change: a pass shown or hidden, an image deleted or relinked.
    shown_ = shown;
    if (failed_shown_ && *failed_shown_ != shown_) { failed_shown_.reset(); attempted_.clear(); reload_ = true; }
  }
  // Failed sources whose file changed (restored, replaced) since the failed read are read again.
  void retry_changed_sources() {
    for (auto it = failed_sources_.begin(); it != failed_sources_.end();)
      if (source_stamp(it->second.locator) != it->second.stamp) {
        retry_.insert(it->first); it = failed_sources_.erase(it);
        attempted_.clear(); reload_ = true;
        if (!timer_.isActive()) timer_.start();
      } else ++it;
  }
  // A placeholder published for an image whose source could not be read.
  static bool load_failed(const core::ImagePixels& pixels) {
    return pixels.half_rgba.empty() && !pixels.external && !pixels.status.empty();
  }
  struct SourceStamp {
    bool exists{}; std::uintmax_t size{}; std::int64_t time{};
    bool operator==(const SourceStamp&) const = default;
  };
  static SourceStamp source_stamp(const std::string& locator) {
    const auto path = std::filesystem::path(std::u8string(locator.begin(), locator.end()));
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error) return {};
    const auto time = std::filesystem::last_write_time(path, error);
    return error ? SourceStamp{} : SourceStamp{true, size, std::int64_t(time.time_since_epoch().count())};
  }
  void refresh() {
    sync_sources();
    const auto images = selected();
    data_source_->refresh();
    gltf_->refresh();
    splat_->refresh();
    // Linked 3D scenes and Gaussian Splat captures have no bitmap interpretation controls.
    const bool gltf_only = !images.empty() && std::ranges::all_of(images, [](const auto& image) { return image.gltf || image.splat; });
    const bool audio_only = !images.empty() && std::ranges::all_of(images, core::is_editorial_audio);
    for (auto* control : {static_cast<QWidget*>(interpretation_title_), static_cast<QWidget*>(input_label_),
        static_cast<QWidget*>(input_), static_cast<QWidget*>(alpha_label_), static_cast<QWidget*>(alpha_),
        static_cast<QWidget*>(native_), static_cast<QWidget*>(rasterize_), static_cast<QWidget*>(apply_scale_)})
      control->setVisible(!audio_only && !gltf_only);
    refresh_pass(images, !audio_only && !gltf_only);
    sequence_->refresh();
    path_->setEnabled(!images.empty()); path_->pending(busy_);
    rasterize_->setEnabled(!busy_ && branch_rasterizer_available() &&
        std::ranges::any_of(images, [](const auto& value) { return !core::is_editorial_audio(value); }));
    native_->setEnabled(!busy_ && !images.empty() && std::ranges::none_of(images, core::is_editorial_audio));
    apply_scale_->setEnabled(!busy_ && selection_can_apply_scale(editor_));
    timing_->refresh();
    timing_title_->setVisible(!timing_->isHidden());
    if (images.empty()) { info_->setText("Select linked media to inspect or repair its link."); return; }
    const auto& image = images.front();
    const bool audio = core::is_editorial_audio(image);
    QString binding;
    for (const auto& item : images) binding += QString::fromStdString(item.id.text()) + '\n';
    const bool mixed_path = std::ranges::any_of(images, [&](const auto& item) { return item.locator != image.locator || item.relative_path != image.relative_path; });
    path_->value(QString::fromStdString(core::stored_reference_path(image.locator, image.relative_path, editor_.references.document_path())),
        QString::fromStdString(image.locator), mixed_path, binding);
    const auto pixels = editor_.frame.image_pixels(image);
    QString state = image.audio_source ? "Linked" : !pixels ? "Loading or unavailable" : pixels->half_rgba.empty() && !core::compact_pixels(*pixels) ?
        QString::fromStdString(pixels->status.empty() ? image.interpretation : pixels->status) : "Linked";
    // A Gaussian Splat has no bitmap: it is linked once its capture is decoded.
    if (image.splat) state = image.splat_source ? QStringLiteral("Linked") : QStringLiteral("Decoding or unavailable");
    // A decoder note on an image that still draws, such as ignored transparency.
    if (state == "Linked" && pixels && !pixels->status.empty() && pixels->status != image.interpretation)
      state += '\n' + QString::fromStdString(pixels->status);
    info_->setText(
        (pixels && pixels->width ? QString::number(pixels->width)+" × "+QString::number(pixels->height)+" source pixels\n" : "") +
        (image.splat ? QString("Gaussian Splat capture · %L1 splats · SH degree %2%3%4\n")
             .arg(qulonglong(image.splat->splat_count)).arg(image.splat->sh_degree)
             .arg(image.splat->lobes ? QString(" · %1 beta lobes").arg(image.splat->lobes) : QString())
             .arg(image.splat->antialiased ? QStringLiteral(" · antialiased") : QString()) :
         gltf_only ? QStringLiteral("Linked 3D scene\n") : audio ? QStringLiteral("Audio clip\n") : QString::number(image.width) + " × " + QString::number(image.height) + " document units\n") +
        QString::fromStdString(image.interpretation) + "\n" + state + "\n" +
        (image.audio_pending ? QStringLiteral("Decoding video sound in the background…\n") :
            image.audio_error.empty() ? QString() : QString::fromStdString(image.audio_error) + '\n') +
        (image.layer ? QString("Photoshop layer %1\n").arg(image.layer) : QString()) +
        (audio ? QString("%1 s · starts at %2 s\n").arg(image.video->duration_seconds, 0, 'f', 2)
            .arg(image.video->start_seconds, 0, 'f', 3) : image.video ? QString("%1 s · %2 fps · starts at %3 s\n")
            .arg(image.video->duration_seconds, 0, 'f', 2).arg(image.video->frames_per_second, 0, 'f', 2)
            .arg(image.video->start_seconds, 0, 'f', 3) : "") +
        QString::fromStdString(health_[image.locator]) +
        (images.size()>1 ? "\n" + QString::number(images.size()) + " selected media" : ""));
    bool mixed = std::ranges::any_of(images,[&](const auto& value) { return value.input_space != image.input_space; });
    input_->setCurrentIndex(mixed ? -1 : static_cast<int>(image.input_space));
    input_->setPlaceholderText("—");
    const bool stills = std::ranges::none_of(images, [](const auto& value) { return value.video.has_value(); });
    input_->setEnabled(!busy_ && stills);
    const bool mixed_alpha = std::ranges::any_of(images,[&](const auto& value) { return value.alpha != image.alpha; });
    alpha_->setCurrentIndex(mixed_alpha ? -1 : static_cast<int>(image.alpha));
    alpha_->setPlaceholderText("—");
    alpha_->setEnabled(!busy_ && stills);
    resize_info();
  }
  bool busy() const { return busy_; }
  void reload_sources() { reload_=true; attempted_.clear(); if (!timer_.isActive()) timer_.start(); }
 private:
  // Lists the passes when every selected image comes from the same multichannel EXR.
  void refresh_pass(const std::vector<core::ImageIntent>& images, bool eligible) {
    const auto* passes = eligible && !images.empty() &&
        std::ranges::all_of(images, [&](const auto& value) {
          return value.digest == images.front().digest && (!value.video || application::is_image_sequence(value));
        }) ?
        pass_inventory(images.front()) : nullptr;
    const bool shown = passes && passes->size() > 1;
    pass_label_->setVisible(shown); pass_->setVisible(shown);
    if (!shown) return;
    if (pass_->count() != int(passes->size()) || std::ranges::any_of(*passes, [&](const auto& pass) {
          return pass_->findData(QString::fromStdString(pass.name)) < 0; })) {
      pass_->clear();
      for (const auto& pass : *passes)
        pass_->addItem(QString::fromStdString(pass.name + " (" + pass.channels + ")"), QString::fromStdString(pass.name));
    }
    const auto& image = images.front();
    const bool mixed = std::ranges::any_of(images, [&](const auto& value) { return value.pass != image.pass; });
    pass_->setCurrentIndex(mixed ? -1 : pass_->findData(QString::fromStdString(image.pass)));
    pass_->setPlaceholderText(mixed ? QStringLiteral("—") : QString::fromStdString(image.pass));
    pass_->setEnabled(!busy_);
  }
  // Pass inventory by source digest, read from the retained source of any image of that file.
  const std::vector<ImagePassInfo>* pass_inventory(const core::ImageIntent& image) {
    if (image.digest.empty()) return nullptr;
    if (const auto found = passes_.find(image.digest); found != passes_.end()) return &found->second;
    for (const auto& candidate : editor_.session.document().raster.images())
      if (candidate.digest == image.digest && (candidate.original || candidate.video_source))
        return &passes_.emplace(image.digest, image_passes(candidate)).first->second;
    return nullptr;
  }
  void resize_info() {
    if(info_)info_->setMinimumHeight(info_->heightForWidth(std::max(100,viewport()->width()-36)));
  }
  void resizeEvent(QResizeEvent* event) override {
    QScrollArea::resizeEvent(event);resize_info();
  }
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (watched == progress_ && event->type() == QEvent::KeyPress &&
        static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
      progress_->cancel(); return true;
    }
    return QScrollArea::eventFilter(watched,event);
  }
  std::vector<core::ImageIntent> selected() const {
    std::vector<core::ImageIntent> images;
    for (const auto& id : editor_.session.inspected_selection().ordered)
      if (const auto* image = editor_.session.document().raster.find_image(id)) images.push_back(*image);
    return images;
  }
  void start(std::vector<core::ImageIntent> images, bool accept, bool place, std::string label,
             bool detect_render_passes = false, std::vector<core::Uuid> undecoded = {}) {
    if (busy_ || images.empty()) return;
    if (editor_.session.transaction_active()) { error_("Finish the active edit first"); return; }
    job_attempts_.clear(); job_stamps_.clear(); job_shown_ = shown_;
    for (const auto& image : images) {
      const auto key = core::image_content_key(image);
      job_attempts_.push_back(image.id.text() + ":" + key);
      attempted_.insert(job_attempts_.back());
      // The source state before the read, for images this load reads rather than reuses.
      if (const auto pixels = editor_.frame.image_pixels(image); !pixels || retry_.contains(key))
        job_stamps_.try_emplace(key, source_stamp(image.locator));
    }
    begin_job(place, std::move(label), "Linked media", "Preparing linked media…");
    job_.start(std::move(images),accept,published(),detect_render_passes,{},{},
               editor_.session.document().timeline().fps, std::move(undecoded));
  }
  // Pixels already decoded for displayed images, which a job reuses and counts against the decoded
  // budget. The evaluator owns them: pixels of hidden render passes give way when memory runs short.
  ImageLinkJob::Cache published() const {
    ImageLinkJob::Cache cache;
    const auto& document = editor_.session.document();
    for (const auto& image : document.raster.images())
      if (!core::image_pass_deferred(document, image))
        if (auto pixels = editor_.frame.image_pixels(image); pixels && !retry_.contains(core::image_content_key(image)))
          cache.emplace(core::image_content_key(image), std::move(pixels));
    return cache;
  }
  // Busy state and the cancellable progress of one preparation job; start the job after.
  void begin_job(bool place, std::string label, const QString& title, const QString& text) {
    busy_ = true; placing_ = place; loading_ = label == "Load Images";
    revision_ = editor_.session.document().mutation_revision(); job_document_ = editor_.session.document().id();
    selection_ = editor_.session.inspected_selection().ordered; label_ = std::move(label);
    progress_ = new ProgressDialog(this,title,text);
    progress_->installEventFilter(this);
    progress_->set_cancel_handler([this] { job_.cancel(); });
    progress_->show();
    if (!timer_.isActive()) timer_.start();
  }
  void poll() {
    poll_audio();
    if (!busy_) {
      bool decoded = false;
      std::vector<core::Uuid> gltf_owners;
      for(const auto& image:editor_.session.document().raster.images())if(image.gltf)gltf_owners.push_back(image.id);
      for(const auto& update:core::poll_gltf_frames(gltf_owners)) {
        editor_.images.video_frame_ready(update.owner);decoded=true;
        if(const auto* image=editor_.session.document().raster.find_image(update.owner))health_[image->locator]=update.error;
      }
      for (const auto& image : editor_.session.document().raster.images()) {
        if (!image.video_source) continue;
        const auto revision = image.video_source->revision();
        // Frames that arrived or changed on disk replace what cached frames already show.
        if (const auto content = image.video_source->content_revision();
            video_content_revisions_[image.id.text()] != content) {
          video_content_revisions_[image.id.text()] = content;
          if (content) editor_.images.video_content_changed();
        }
        if (video_revisions_[image.id.text()] == revision) continue;
        video_revisions_[image.id.text()] = revision;
        editor_.images.video_frame_ready(image.id);
        health_[image.locator] = image.video_source->error(); decoded = true;
      }
      // Frames that sampled an Optical Flow Field before its analysis reached them.
      if (const auto flow = core::optical_flow_analysis_revision() + core::depth_ai_analysis_revision(); flow != flow_revision_) {
        flow_revision_ = flow;
        if (editor_.frame.optical_flow_pending()) {
          for (const auto& field : editor_.session.document().fields())
            if (field.kind == core::FieldKind::optical_flow || field.kind == core::FieldKind::depth_ai) { editor_.images.video_frame_ready(field.id); decoded = true; }
          // Direct-video FX can also wait for the same accumulated motion cache.
          for (const auto& image : editor_.session.document().raster.images())
            if (image.video_source) { editor_.images.video_frame_ready(image.id); decoded = true; }
        }
      }
      if (decoded) changed_();
      if (reload_ && !editor_.session.transaction_active()) {
        reload_ = false;
        std::vector<core::ImageIntent> images;
        for (const auto& image : editor_.session.document().raster.images())
          if (!core::image_pass_deferred(editor_.session.document(), image)) images.push_back(image);
        start(std::move(images),false,false,"Load Images");
      }
      // Without video media or pending work there is nothing to deliver; refresh(),
      // reload_sources() and start() resume polling.
      if (!busy_ && !audio_busy_ && !reload_ && !core::gltf_frames_pending() && std::ranges::none_of(editor_.session.document().raster.images(),
          [](const auto& image) { return image.video_source != nullptr || image.gltf.has_value(); })) timer_.stop();
      return;
    }
    auto result = job_.take(); if (!result) return;
    busy_ = false;
    const bool cancelled = progress_->was_canceled();
    progress_->finish(); progress_->setParent(nullptr); progress_->deleteLater(); progress_ = nullptr;
    if (result->cancelled || cancelled) { refresh(); return; }
    if (job_document_ != editor_.session.document().id() || revision_ != editor_.session.document().mutation_revision() ||
        editor_.session.transaction_active() || (!loading_ && selection_ != editor_.session.inspected_selection().ordered)) {
      // A load overtaken by an edit runs again for the current document.
      if (loading_ && job_document_ == editor_.session.document().id()) {
        for (const auto& attempt : job_attempts_) attempted_.erase(attempt);
        reload_ = true; refresh(); return;
      }
      error_("Image operation cancelled because the document or selection changed"); refresh(); return;
    }
    if (!result->error.empty()) {
      if (loading_) failed_shown_ = job_shown_;  // Retried once the shown images change.
      path_->error(QString::fromStdString(result->error)); error_(QString::fromStdString(result->error)); refresh(); return;
    }
    try {
      // Detected render passes are published by content key; their group is placed below.
      for (auto& prepared : result->pass_images) editor_.images.publish_image(core::image_content_key(prepared.intent),prepared.pixels);
      attempted_.clear();
      std::vector<core::ImageIntent> intents;
      for (auto& prepared : result->images) {
        if (placing_ && !prepared.intent.gltf && !prepared.intent.splat && !core::is_editorial_audio(prepared.intent)) {
          prepared.intent.width = prepared.pixels->width; prepared.intent.height = prepared.pixels->height;
        }
        const auto key = core::image_content_key(prepared.intent);
        if (loading_) note_load(key, prepared);
        if (loading_ || prepared.intent.gltf || prepared.intent.splat) editor_.images.retain_image_original(prepared.intent);
        editor_.images.publish_image(key,prepared.pixels);
        if (!loading_) health_.erase(prepared.intent.locator);
        intents.push_back(prepared.intent);
      }
      intents.insert(intents.end(), std::make_move_iterator(result->undecoded.begin()),
                     std::make_move_iterator(result->undecoded.end()));
      const auto action = loading_ ? core::ActionResult{true,{}} : placing_ ?
          editor_.images.place_images(std::move(intents),mode_,reference_,std::move(result->render_passes)) : editor_.images.replace_images(std::move(intents),label_);
      if (!action.ok) { path_->error(QString::fromStdString(action.message)); error_(QString::fromStdString(action.message)); }
      if (loading_) retry_changed_sources();  // A file that changed while it was read.
      changed_();
    } catch (const std::exception& error) { error_(QString::fromUtf8(error.what())); }
    refresh();
  }
  // Records a failed read with the source state seen before it; a successful read clears it.
  void note_load(const std::string& key, const PreparedImage& prepared) {
    const auto stamp = job_stamps_.find(key);
    if (stamp == job_stamps_.end()) return;  // Reused pixels: nothing was read.
    retry_.erase(key);
    if (!prepared.pixels || !load_failed(*prepared.pixels)) { failed_sources_.erase(key); return; }
    failed_sources_[key] = {prepared.intent.locator, stamp->second};
    const auto directory = QFileInfo(QString::fromStdString(prepared.intent.locator)).absolutePath();
    if (!directory.isEmpty() && !watcher_.directories().contains(directory)) watcher_.addPath(directory);
  }
  void poll_audio() {
    const auto generation = editor_.session.document_session_generation();
    if (audio_busy_ && audio_generation_ != generation) audio_job_.cancel();
    // Source publication must not invalidate a placement or enter an authored edit.
    if (busy_ || editor_.session.transaction_active()) return;
    if (audio_busy_) {
      auto result = audio_job_.take();
      if (!result) return;
      audio_busy_ = false;
      if (!result->cancelled && audio_generation_ == generation) {
        for (const auto& prepared : result->images) {
          const auto* current = editor_.session.document().raster.find_image(prepared.intent.id);
          if (!current || !current->audio_pending || current->locator != prepared.intent.locator ||
              current->digest != prepared.intent.digest) continue;
          // Attach only source facts to the current intent. Edits/keys/selection
          // made during decoding must not be overwritten by the worker snapshot.
          editor_.images.retain_image_original(prepared.intent);
          if (!prepared.intent.audio_error.empty()) error_(QString::fromStdString(prepared.intent.audio_error));
        }
        changed_(); refresh();
      }
    }
    for (const auto& image : editor_.session.document().raster.images()) if (image.audio_pending) {
      audio_generation_ = generation; audio_busy_ = true;
      audio_job_.start_audio(image); break;
    }
  }
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> error_;
  ImageSourceControls* data_source_{};
  QLabel* info_{}; QComboBox* input_{}; QComboBox* alpha_{}; QPushButton* native_{}; QPushButton* rasterize_{};
  QPushButton* apply_scale_{}; ProgressDialog* progress_{};
  ReferencePathField* path_{};
  VideoTimingControls* timing_{};
  GltfControls* gltf_{};
  SplatControls* splat_{};
  QLabel* timing_title_{};
  QLabel *interpretation_title_{}, *input_label_{}, *alpha_label_{}, *pass_label_{};
  QComboBox* pass_{};
  std::unordered_map<std::string, std::vector<ImagePassInfo>> passes_;  // By source digest.
  QTimer timer_;
  QFileSystemWatcher watcher_;
  std::unordered_map<std::string,std::string> health_;
  std::unordered_map<std::string,std::uint64_t> video_revisions_;
  std::unordered_map<std::string,std::uint64_t> video_content_revisions_;
  ImageSequenceControls* sequence_{};
  std::uint64_t flow_revision_{};
  std::unordered_set<std::string> attempted_;
  // Failed loads: sources by content key with their state before the read, the keys due to be
  // read again, and the shown images when a whole load batch failed.
  struct FailedSource { std::string locator; SourceStamp stamp; };
  std::unordered_map<std::string, FailedSource> failed_sources_;
  std::unordered_set<std::string> retry_;
  std::optional<std::size_t> failed_shown_;
  std::size_t shown_{}, job_shown_{};
  std::vector<std::string> job_attempts_;
  std::unordered_map<std::string, SourceStamp> job_stamps_;
  ImageLinkJob job_;
  ImageLinkJob audio_job_;
  std::uint64_t audio_generation_{};
  std::uint64_t sources_generation_{}, sources_history_{}, sources_mutation_{};
  bool sources_synced_{};
  bool audio_busy_{};
  core::Uuid document_, job_document_;
  std::uint64_t revision_{};
  std::vector<core::Uuid> selection_;
  bool busy_{}, placing_{}, loading_{}, reload_{}, reference_{};
  core::CreationMode mode_{};
  std::string label_;
};
} // namespace vecto::ui::windows
