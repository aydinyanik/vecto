        if (type == "drawing-layer") {
          const auto* exposures = node.member("exposures");
          if (!exposures || exposures->kind != Json::Kind::array || exposures->array.size() > kMaximumDrawingExposures)
            return invalid("Invalid Drawing Layer exposures");
          auto& sheet = value.drawing_sheet.emplace();
          const auto read_exposure = [](const Json& entry) { return read_drawing_exposure(entry); };
          sheet.exposures.reserve(exposures->array.size());
          for (const auto& entry : exposures->array) {
            auto exposure = read_exposure(entry);
            if (!exposure) return invalid("Invalid Drawing Layer exposure");
            sheet.exposures.push_back(std::move(*exposure));
          }
          if (const auto* roles = node.member("drawing_roles")) {
            if (roles->kind != Json::Kind::array || roles->array.size() > kMaximumDrawingExposures)
              return invalid("Invalid Drawing Layer roles");
            for (const auto& entry : roles->array) {
              if (entry.kind != Json::Kind::array || entry.array.size() != 2 || entry.array[0].kind != Json::Kind::string ||
                  entry.array[1].kind != Json::Kind::number || entry.array[1].number < 1 ||
                  entry.array[1].number >= kDrawingRoleCount || std::floor(entry.array[1].number) != entry.array[1].number)
                return invalid("Invalid Drawing Layer role");
              sheet.roles.push_back({Uuid{entry.array[0].string}, DrawingRole(std::uint8_t(entry.array[1].number))});
            }
          }
          if (const auto* onion = node.member("onion")) {
            if (onion->kind != Json::Kind::boolean) return invalid("Invalid Drawing Layer onion");
            sheet.onion = onion->boolean;
          }
          if (const auto* chart = node.member("mouth_chart")) {
            const auto* dialogue = chart->kind == Json::Kind::object ? chart->member("dialogue") : nullptr;
            const auto* phonemes = chart->kind == Json::Kind::object ? chart->member("phonemes") : nullptr;
            if (!dialogue || dialogue->kind != Json::Kind::string || !phonemes || phonemes->kind != Json::Kind::array ||
                phonemes->array.size() > kMaximumMouthPhonemes)
              return invalid("Invalid Drawing Layer mouth chart");
            auto& mouth = sheet.mouth_chart.emplace();
            mouth.dialogue = Uuid{dialogue->string};
            for (const auto& entry : phonemes->array) {
              if (entry.kind != Json::Kind::array || entry.array.size() != 2 || entry.array[0].kind != Json::Kind::string ||
                  entry.array[1].kind != Json::Kind::string)
                return invalid("Invalid Drawing Layer mouth phoneme");
              mouth.phonemes.push_back({entry.array[0].string, Uuid{entry.array[1].string}});
            }
          }
          if (const auto* takes = node.member("takes")) {
            const auto* active = node.member("active_take");
            if (takes->kind != Json::Kind::array || takes->array.size() > kMaximumDrawingTakes || !active ||
                active->kind != Json::Kind::number || active->number < 0 || std::floor(active->number) != active->number ||
                active->number >= double(takes->array.size()))
              return invalid("Invalid Drawing Layer takes");
            sheet.active_take = std::uint32_t(active->number);
            for (const auto& entry : takes->array) {
              const auto* name = entry.kind == Json::Kind::object ? entry.member("name") : nullptr;
              const auto* list = entry.kind == Json::Kind::object ? entry.member("exposures") : nullptr;
              if (!name || name->kind != Json::Kind::string || !list || list->kind != Json::Kind::array ||
                  list->array.size() > kMaximumDrawingExposures)
                return invalid("Invalid Drawing Layer take");
              auto& take = sheet.takes.emplace_back();
              take.name = name->string;
              for (const auto& cell : list->array) {
                auto exposure = read_exposure(cell);
                if (!exposure) return invalid("Invalid Drawing Layer take exposure");
                take.exposures.push_back(std::move(*exposure));
              }
            }
          }
          if (const auto* links = node.member("library_links")) {
            if (links->kind != Json::Kind::array || links->array.size() > kMaximumDrawingExposures)
              return invalid("Invalid Drawing Layer library links");
            for (const auto& entry : links->array) {
              if (entry.kind != Json::Kind::array || entry.array.size() != 3 ||
                  std::ranges::any_of(entry.array, [](const Json& part) { return part.kind != Json::Kind::string; }))
                return invalid("Invalid Drawing Layer library link");
              sheet.library_links.push_back({entry.array[0].string, Uuid{entry.array[1].string}, Uuid{entry.array[2].string}});
            }
          }
          if (const auto* scan = node.member("scan_cleanup")) {
            auto& cleanup = sheet.scan_cleanup.emplace();
            if (scan->kind != Json::Kind::object || !read_bool(*scan, "enabled", cleanup.enabled, error) ||
                !read_number(*scan, "paper", cleanup.paper, error) || !read_number(*scan, "ink", cleanup.ink, error) ||
                !read_bool(*scan, "remove_paper", cleanup.remove_paper, error))
              return invalid("Invalid Drawing Layer scan cleanup");
          }
          if (const auto* marks = node.member("scan_registration")) {
            auto& registration = sheet.scan_registration.emplace();
            if (marks->kind != Json::Kind::object || !read_string(*marks, "reference", registration.reference, error) ||
                !read_number(*marks, "ax", registration.a.x, error) || !read_number(*marks, "ay", registration.a.y, error) ||
                !read_number(*marks, "bx", registration.b.x, error) || !read_number(*marks, "by", registration.b.y, error) ||
                !read_number(*marks, "radius", registration.radius, error))
              return invalid("Invalid Drawing Layer scan registration");
          }
          if (!valid_drawing_sheet(sheet)) return invalid("Invalid Drawing Layer exposures");
        }
