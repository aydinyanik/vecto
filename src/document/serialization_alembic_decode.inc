        if (const auto* reference = node.member("alembic")) {
          value.alembic.emplace();
          if (!read_string(*reference, "locator", value.alembic->locator, error) ||
              !read_string(*reference, "fingerprint", value.alembic->fingerprint, error)) return invalid(error);
          if (reference->member("relative_path") && !read_bool(*reference, "relative_path", value.alembic->relative_path, error)) return invalid(error);
        }
        if (const auto* proxy = node.member("alembic_proxy")) {
          value.alembic_proxy.emplace();
          auto& binding = *value.alembic_proxy;
          std::string schema_name;
          if (!read_string(*proxy, "reference", binding.reference, error) ||
              !is_uuid_v7(binding.reference.text()) || !read_string(*proxy, "path", binding.path, error) ||
              !read_string(*proxy, "schema", schema_name, error) || (schema_name != "IXform" && schema_name != "ICamera") ||
              !read_bool(*proxy, "held_visible", binding.held_visible, error)) return invalid("Invalid Alembic proxy binding");
          binding.schema = schema_name == "ICamera" ? AlembicSchema::camera : AlembicSchema::xform;
          const auto* matrix = proxy->member("held_matrix");
          if (!matrix || matrix->kind != Json::Kind::array || matrix->array.size() != 16)
            return invalid("Invalid Alembic held matrix");
          for (std::size_t i = 0; i < 16; ++i) {
            if (matrix->array[i].kind != Json::Kind::number) return invalid("Invalid Alembic matrix component");
            binding.held_matrix[i] = matrix->array[i].number;
          }
        }
