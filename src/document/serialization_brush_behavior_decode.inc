      if (const auto* behavior = json.member("brush_behavior")) {
        const auto* textures = behavior->member("textures");
        const auto* secondary = behavior->member("secondary");
        const auto* values = behavior->member("values");
        if (!textures || textures->kind != Json::Kind::array || textures->array.size() > 8 || !secondary ||
            !values || values->kind != Json::Kind::array || values->array.size() > 18000) return false;
        // Embedded grain and tip images: dimensions within the import limit and a
        // base64 grayscale PNG. They decode together once the behavior is read,
        // sharing buffers and the image budget across the whole document.
        std::vector<std::pair<std::string_view, BrushTextureImage*>> png_jobs;
        const auto read_image = [&](const Json& item, BrushTextureImage& image) {
          const auto* width = item.member("width");
          const auto* height = item.member("height");
          const auto* png = item.member("png");
          if (!read_string(item, "name", image.name, error) || !png || png->kind != Json::Kind::string ||
              !width || !height || width->kind != Json::Kind::number || height->kind != Json::Kind::number ||
              !std::isfinite(width->number) || !std::isfinite(height->number) ||
              width->number < 0 || width->number > kBrushTextureImageLimit || height->number < 0 ||
              height->number > kBrushTextureImageLimit ||
              std::floor(width->number) != width->number || std::floor(height->number) != height->number) return false;
          image.width = static_cast<std::uint32_t>(width->number);
          image.height = static_cast<std::uint32_t>(height->number);
          if ((image.width && image.height) == png->string.empty()) return false;
          if (png->string.empty()) return true;
          png_jobs.emplace_back(png->string, &image);
          return true;
        };
        entry.brush_behavior.write().textures.reserve(textures->array.size());  // keeps job targets stable
        for (const auto& item : textures->array) {
          BrushTextureLayer layer;
          if (!read_string(item, "id", layer.id, error) || !read_string(item, "layer_name", layer.name, error))
            return false;
          if (!read_image(item, entry.brush_behavior.write().textures.emplace_back(std::move(layer)).image)) return false;
        }
        if (const auto* tip = behavior->member("tip_image"); tip && !read_image(*tip, entry.brush_behavior.write().tip_image))
          return false;
        if (const auto* dual = behavior->member("dual_texture");
            dual && (!read_string(*dual, "layer_name", entry.brush_behavior.write().dual_texture.name, error) ||
                     !read_image(*dual, entry.brush_behavior.write().dual_texture.image))) return false;
        auto& source = entry.brush_behavior.write().secondary;
        std::string tip, texture;
        if (!read_string(*secondary, "name", source.name, error) || !read_string(*secondary, "tip", tip, error) ||
            !read_string(*secondary, "texture", texture, error)) return false;
        const auto tip_mode = stroke_animation_mode<BrushTip>(tip);
        const auto texture_mode = stroke_animation_mode<BrushTexture>(texture);
        if (!tip_mode || !texture_mode || !read_brush_art(secondary->member("art"), source.art)) return false;
        if (const auto* image = secondary->member("image"); image && !read_image(*image, source.image)) return false;
        source.tip = *tip_mode; source.texture = *texture_mode;
        const auto read_number = [&](std::string_view field, double& value) {
          const auto* number = secondary->member(field);
          if (!number || number->kind != Json::Kind::number) return false;
          value = number->number; return true;
        };
        if (!read_number("texture_amount", source.texture_amount) || !read_number("flattening", source.flattening) ||
            !read_number("angle", source.angle)) return false;
        const auto* curves=behavior->member("curves");
        if(!curves || curves->kind!=Json::Kind::array || curves->array.size()!=brush_channels.size()+3*(entry.brush_behavior.get().textures.size()+1))return false;
        std::vector<std::string> seen;
        for(const auto& curve:curves->array) {
          if(curve.kind!=Json::Kind::array || curve.array.size()!=2 || curve.array[0].kind!=Json::Kind::string ||
              curve.array[1].kind!=Json::Kind::array || curve.array[1].array.size()<2 || curve.array[1].array.size()>64)return false;
          auto* mapping=brush_mapping(entry.brush_behavior.write(),curve.array[0].string);
          if(!mapping || std::ranges::find(seen,curve.array[0].string)!=seen.end())return false;
          seen.push_back(curve.array[0].string); mapping->curve.clear();
          // The curve points are profile point records.
          const auto profile=brush_curve_profile(curve.array[0].string,entry.id);
          if(!read_record_profile(&curve.array[1],mapping->curve,owner,profile.pattern,profile.ids,hint,false))return false;
        }
        seen.clear();
        for (const auto& item : values->array) {
          if (item.kind != Json::Kind::array || item.array.size() != 2 || item.array[0].kind != Json::Kind::string) return false;
          BrushComponentEdit edit; edit.field = item.array[0].string;
          if (std::ranges::find(seen, edit.field) != seen.end()) return false;
          seen.push_back(edit.field);
          const auto& value = item.array[1];
          if (value.kind == Json::Kind::number) edit.value = value.number;
          else if (value.kind == Json::Kind::boolean) edit.value = value.boolean;
          else if (value.kind == Json::Kind::string) edit.value = value.string;
          else return false;
          if (!apply_brush_edit(entry.brush_behavior.write(), edit)) return false;
        }
        if (!decode_brush_image_png(png_jobs, brush_images, error) || !valid_brush_behavior(entry.brush_behavior.get())) return false;
      }
