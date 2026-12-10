  s.format=new GroupedComboBox(content); s.format->setObjectName("OutputFormat");
  s.format->setAccessibleName(QStringLiteral("Output format"));
  s.format->addItems({QStringLiteral("PNG · Lossless RGBA"),QStringLiteral("JPEG · 8-bit sRGB · 4:4:4"),QStringLiteral("OpenEXR · linear sRGB"),QStringLiteral("SVG · Vector + embedded images"),QStringLiteral("AV1 · Video"),QStringLiteral("TIFF · 16-bit RGBA"),QStringLiteral("PDF · Vector print")});
  s.format->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon); s.format->setMinimumContentsLength(12);
  bind_combo_default(s.format,0); s.format_fields->addRow(QStringLiteral("Format"),s.format);
  s.svg_raster_scale=new ScrubbableDoubleSpinBox(content); s.svg_raster_scale->setObjectName("OutputSvgRasterScale");
  s.svg_raster_scale->setFieldLabel(QStringLiteral("Raster scale")); s.svg_raster_scale->setAccessibleName(QStringLiteral("SVG raster fallback scale"));
  s.svg_raster_scale->setRange(.25,8); s.svg_raster_scale->setDecimals(2); s.svg_raster_scale->setSuffix(QStringLiteral(" ×"));
  s.svg_raster_scale->setSingleStep(.25); s.svg_raster_scale->setScrubStep(.01); s.svg_raster_scale->setScrubModifierSteps(.001,.1);
  s.svg_raster_scale->setDefaultValue(1); s.svg_raster_scale->setValue(1);
  s.svg_raster_scale->setToolTip(QStringLiteral("Resolution of unsupported effects and paints only, relative to output dimensions. Paths and gradients remain vector; text is outlined."));
  quality_rows->addWidget(s.svg_raster_scale);
  s.jpeg_quality=new ScrubbableDoubleSpinBox(content); s.jpeg_quality->setObjectName("OutputJpegQuality");
  s.jpeg_quality->setFieldLabel(QStringLiteral("Quality")); s.jpeg_quality->setAccessibleName(QStringLiteral("JPEG quality"));
  s.jpeg_quality->setRange(1,100); s.jpeg_quality->setDecimals(0); s.jpeg_quality->QDoubleSpinBox::setDecimals(0);
  s.jpeg_quality->setSingleStep(1); s.jpeg_quality->setScrubStep(1); s.jpeg_quality->setScrubModifierSteps(1,10);
  s.jpeg_quality->setDefaultValue(95); s.jpeg_quality->setValue(95); quality_rows->addWidget(s.jpeg_quality);
  s.png_compression=new ScrubbableDoubleSpinBox(content); s.png_compression->setObjectName("OutputPngCompression");
  s.png_compression->setFieldLabel(QStringLiteral("Compression")); s.png_compression->setAccessibleName(QStringLiteral("PNG compression level"));
  s.png_compression->setRange(0,9); s.png_compression->setDecimals(0); s.png_compression->QDoubleSpinBox::setDecimals(0);
  s.png_compression->setSingleStep(1); s.png_compression->setScrubStep(1); s.png_compression->setDefaultValue(6);
  s.png_compression->setValue(6); s.png_compression->setToolTip(QStringLiteral("Lossless zlib level: 0 is fastest; 9 produces the smallest files"));
  s.bit_depth=new QComboBox(content); s.bit_depth->setObjectName("OutputBitDepth");
  s.bit_depth->setAccessibleName(QStringLiteral("Bit depth"));
  s.bit_depth->addItems({QStringLiteral("8-bit"),QStringLiteral("16-bit")});
  s.bit_depth->setToolTip(QStringLiteral("Integer precision per channel in the artboard output profile (PNG, and CMYK TIFF ink); 16-bit avoids banding in smooth gradients"));
  bind_combo_default(s.bit_depth,0); s.format_fields->addRow(QStringLiteral("Bit depth"),s.bit_depth);
  s.precision=new QComboBox(content); s.precision->setObjectName("OutputExrPrecision");
  s.precision->setAccessibleName(QStringLiteral("EXR storage precision"));
  s.precision->addItems({QStringLiteral("Half · 16-bit float"),QStringLiteral("Float · 32-bit float")});
  s.precision->setToolTip(QStringLiteral("Storage precision; renderer composition remains linear RGBA16F"));
  bind_combo_default(s.precision,0); s.format_fields->addRow(QStringLiteral("Precision"),s.precision);
  s.exr_compression=new QComboBox(content); s.exr_compression->setObjectName("OutputExrCompression");
  s.exr_compression->setAccessibleName(QStringLiteral("EXR compression"));
  s.exr_compression->addItems({QStringLiteral("None"),QStringLiteral("RLE"),QStringLiteral("ZIP · 16 scanlines"),
      QStringLiteral("ZIPS · single scanline"),QStringLiteral("PIZ"),QStringLiteral("PXR24 · lossy float"),
      QStringLiteral("B44 · lossy half"),QStringLiteral("B44A · lossy half"),QStringLiteral("DWAA · lossy"),QStringLiteral("DWAB · lossy")});
  s.exr_compression->setToolTip(QStringLiteral("ZIP, ZIPS, PIZ and RLE are lossless; PXR24, B44, B44A, DWAA and DWAB are lossy"));
  bind_combo_default(s.exr_compression,2); s.format_fields->addRow(QStringLiteral("Compression"),s.exr_compression);
  format_rows->addWidget(s.png_compression);
  s.exr_dwa_level=new ScrubbableDoubleSpinBox(content); s.exr_dwa_level->setObjectName("OutputExrDwaLevel");
  s.exr_dwa_level->setFieldLabel(QStringLiteral("DWA level")); s.exr_dwa_level->setAccessibleName(QStringLiteral("EXR DWA compression level"));
  s.exr_dwa_level->setRange(1,500); s.exr_dwa_level->setDecimals(1); s.exr_dwa_level->setSingleStep(1);
  s.exr_dwa_level->setScrubStep(1); s.exr_dwa_level->setScrubModifierSteps(.1,10); s.exr_dwa_level->setDefaultValue(45);
  s.exr_dwa_level->setValue(45); s.exr_dwa_level->setToolTip(QStringLiteral("Higher values produce smaller files with greater loss; OpenEXR defaults to 45"));
  format_rows->addWidget(s.exr_dwa_level);
  s.av1=std::make_unique<OutputAv1Controls>(content,format_rows,
      [this](const core::Av1Settings& value){state_->draft.av1=value; summarize();},
      [this]{apply_settings();},
      [this]{set_draft(state_->committed); summarize();});
  s.pdf=std::make_unique<OutputPdfControls>(content,format_rows,
      [this](const core::PdfSettings& value){state_->draft.pdf=value; summarize();},
      [this]{apply_settings();},
      [this]{set_draft(state_->committed); summarize();});
  s.pixel_art=std::make_unique<OutputPixelArtControls>(content,format_rows,
      [this](const core::RasterExportPreset& value) {
        auto& draft=state_->draft;
        draft.pixel_snap=value.pixel_snap;
        draft.antialiasing=value.antialiasing;
        draft.upscale=value.upscale;
        draft.sprite_sheet=value.sprite_sheet;
        draft.sprite_columns=value.sprite_columns;
        draft.sprite_padding=value.sprite_padding;
        summarize();
      },
      [this]{apply_settings();},
      [this]{set_draft(state_->committed); summarize();});
  s.ffmpeg=std::make_unique<OutputFfmpegControls>(content,format_rows,s.format,
      [this](const core::FfmpegSettings& value){state_->draft.ffmpeg=value; summarize();},
      [this]{apply_settings();},
      [this]{set_draft(state_->committed); summarize();});
