        if (const auto* links = node.member("linked_fonts")) {
          if (!expect_kind(links, Json::Kind::array, "linked_fonts", error) || links->array.size() > 256) return invalid("Invalid font bindings");
          for (const auto& item : links->array) {
            LinkedFont link;
            if (!read_string(item, "family", link.family, error) ||
                !read_string(item, "resolved_family", link.resolved_family, error) ||
                !read_string(item, "locator", link.locator, error) ||
                !read_string(item, "digest", link.digest, error) ||
                !read_string(item, "style", link.style, error) ||
                !read_bool(item, "relative_path", link.relative_path, error)) return invalid(error);
            value.linked_fonts.push_back(std::move(link));
          }
        }
