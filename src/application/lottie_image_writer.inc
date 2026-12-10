// LOTTIE-007 image layers (Writer members). Included by lottie_serializer.cpp.
  void image_layer(AppearanceImage& image,std::vector<std::string>& layers,
      std::unordered_map<std::string,std::size_t>& parents) {
    check(plan.stop);
    const auto index=plan.row(image.owner);
    const auto id=image_asset(plan,image,scene.artboard_color);
    const auto asset=std::ranges::find(plan.result.assets,id,&LottieAsset::id);
    if(asset->references==1) {
      auto text=asset_json(*asset,plan.result.delivery);
      plan.result.rows[index].bytes.assets+=text.size();assets.push_back(std::move(text));
    }
    std::optional<std::size_t> parent;
    if(plan.moves(image.owner))parent=chain(image.owner,layers,parents);
    // Asset pixels -> owner-local rectangle (source image) or bind-pose world
    // region (raster) -> composition pixels. An animated chain owns the owner frame.
    const AffineTransform placement{image.rect.width/asset->width,0,0,image.rect.height/asset->height,image.rect.x,image.rect.y};
    const double s=plan.result.scale;
    const AffineTransform composition{s,0,0,s,-plan.result.origin.x*s,-plan.result.origin.y*s};
    AffineTransform matrix;
    if(image.raster) {
      if(parent) {
        const auto back=inverse(image.bind);if(!back)throw std::runtime_error("Singular effect raster owner transform.");
        matrix=compose(*back,placement);
      } else matrix=compose(composition,placement);
    } else matrix=parent?placement:compose(composition,compose(image.bind,placement));
    const auto visibility=plan.visibility_opacities.find(image.owner.text());
    const auto* visible=visibility==plan.visibility_opacities.end()?nullptr:&visibility->second;
    const std::string_view opacity=visible?std::string_view(visible->json):std::string_view{};
    // Exact signed SVD (as matrix_transforms): the inner rotation needs its own
    // layer; null parents never pass opacity, so visibility stays on the image.
    const auto e=(matrix.a+matrix.d)/2,f=(matrix.a-matrix.d)/2,g=(matrix.b+matrix.c)/2,h=(matrix.b-matrix.c)/2;
    const double inner=(std::atan2(h,e)-std::atan2(g,f))*90/std::numbers::pi;
    auto [outer,unused]=matrix_transforms(matrix,false,std::abs(inner)<1e-9?opacity:std::string_view{});
    std::string ks=outer;
    if(std::abs(inner)>=1e-9) {
      auto& row=plan.result.rows[index];
      if(++next_layer>10000)throw std::runtime_error("Lottie exceeds the 10,000 layer candidate budget");
      const auto null_index=next_layer;
      auto text=header(3,row.name,row.source,null_index)+"\"ks\":"+outer+(parent?",\"parent\":"+std::to_string(*parent):"")+'}';
      row.bytes.transforms+=outer.size();row.bytes.metadata+=text.size()-outer.size();layers.push_back(std::move(text));
      parent=null_index;ks=transform({},{1,1},inner,1,false,opacity);
    }
    auto& row=plan.result.rows[index];
    if(visible) {
      row.stored_keys+=visible->keys;stored_keys+=visible->keys;
      if(stored_keys>65536)throw std::runtime_error("Lottie exceeds the 65,536 stored-key budget");
    }
    auto text=layer_header(2,row)+"\"refId\":"+quote(id)+",\"ks\":"+ks+(parent?",\"parent\":"+std::to_string(*parent):"")+'}';
    row.bytes.transforms+=ks.size();row.bytes.metadata+=text.size()-ks.size();
    layers.push_back(std::move(text));++plan.result.image_layers;
    if(row.status!=LottieStatus::blocked) {
      // Pixels outrank any vector conversion that later passes recorded for the owner.
      if(image.raster)row.status=LottieStatus::raster_fallback;
      else {
        if(row.status==LottieStatus::not_in_output)row.status=LottieStatus::native;
        row.reason="Source image delivered as a shared sRGB PNG asset ("+std::string(lottie_asset_delivery_name(plan.result.delivery))+
            ", "+std::to_string(asset->width)+" × "+std::to_string(asset->height)+" px, "+std::to_string(asset->png.size())+" bytes).";
      }
      if(image.flatten && row.reason.find("flattened")==std::string::npos)
        row.reason+=" Fractional alpha is flattened over the opaque artboard in linear light; players blend alpha in sRGB.";
    }
  }
