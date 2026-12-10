  // Page guides are presentation only, including on unit/print-setting edits
  // which deliberately do not invalidate canonical geometry or renderer caches.
  for(const auto& board:editor_.session.document().artboards()) {
    if(board.visibility==core::Visibility::off) continue;
    const auto world=core::affine_from(board.transform);
    const auto quad=[&](double x,double y,double width,double height) {
      return std::array<core::Point,4>{core::transform_point(world,{x,y}),
          core::transform_point(world,{x+width,y}),core::transform_point(world,{x+width,y+height}),
          core::transform_point(world,{x,y+height})};
    };
    const auto& bleed=board.settings.bleed;
    if(bleed!=core::PageEdges{}) overlay.artboard_bleed_guides.push_back(quad(-bleed.left,-bleed.top,
        board.width+bleed.left+bleed.right,board.height+bleed.top+bleed.bottom));
    const auto& margin=board.settings.margins;
    if(margin!=core::PageEdges{}) overlay.artboard_margin_guides.push_back(quad(margin.left,margin.top,
        board.width-margin.left-margin.right,board.height-margin.top-margin.bottom));
  }
